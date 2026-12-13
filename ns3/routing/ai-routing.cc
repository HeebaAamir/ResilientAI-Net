#include "ai-routing.h"

#include "dijkstra.h"
#include "../metrics/metrics.h"

#include "ns3/point-to-point-module.h"
#include "ns3/ipv4-static-routing-helper.h"

#include <iostream>
#include <algorithm>

using namespace std;
using namespace ns3;

bool InstallAiRoutes(
    NodeContainer nodes,
    vector<LinkInfo>* links,
    shared_ptr<vector<vector<int>>> graph,
    uint32_t sourceNode,
    uint32_t destinationNode,
    Ipv4Address destination,
    ControllerClient& controller
)
{
    if (!links || !graph ||
        sourceNode >= nodes.GetN() ||
        destinationNode >= nodes.GetN())
    {
        cerr << "ERROR: Invalid AI routing input." << endl;
        return false;
    }

    vector<uint32_t> path;
    vector<bool> visited(nodes.GetN(), false);

    uint32_t current = sourceNode;
    path.push_back(current);
    visited[current] = true;

    cout << "\nStarting AI route selection..." << endl;

    while (current != destinationNode)
    {
        vector<NeighborInfo> neighbors;

        // Block previously visited nodes to prevent routing loops.
        vector<vector<int>> availableGraph = *graph;

        for (uint32_t node = 0; node < nodes.GetN(); node++)
        {
            if (visited[node])
            {
                for (uint32_t j = 0; j < nodes.GetN(); j++)
                {
                    availableGraph[node][j] = 0;
                    availableGraph[j][node] = 0;
                }
            }
        }

        // Collect only active neighbors that can still reach the destination.
        for (const auto& link : *links)
        {
            if (!link.linkUp)
                continue;

            uint32_t neighbor;

            if (link.nodeA == current)
                neighbor = link.nodeB;
            else if (link.nodeB == current)
                neighbor = link.nodeA;
            else
                continue;

            if (neighbor >= nodes.GetN() || visited[neighbor])
                continue;

            vector<int> remainingPath;

            if (neighbor == destinationNode)
            {
                remainingPath.push_back(neighbor);
            }
            else
            {
                remainingPath = dijkstra(
                    availableGraph,
                    neighbor,
                    destinationNode
                );
            }

            if (remainingPath.empty())
                continue;

            const auto& metric = linkMetrics[link.linkId];

            double delayMs = metric.delaySamples > 0
                ? metric.delaySumMs / metric.delaySamples
                : -1.0;

            uint64_t totalDrops =
                metric.droppedPackets + metric.queueDroppedPackets;

            double lossRate = metric.txPackets > 0
                ? std::min(
                    1.0,
                    static_cast<double>(totalDrops) / metric.txPackets
                  )
                : -1.0;

            uint32_t queueOccupancy = 0;

            for (uint32_t side = 0; side < 2; side++)
            {
                Ptr<PointToPointNetDevice> device =
                    DynamicCast<PointToPointNetDevice>(
                        link.devices.Get(side)
                    );

                if (device && device->GetQueue())
                    queueOccupancy += device->GetQueue()->GetNPackets();
            }

            neighbors.push_back({
                neighbor,
                delayMs,
                lossRate,
                queueOccupancy
            });
        }

        if (neighbors.empty())
        {
            cerr << "ERROR: No loop-free route to destination." << endl;
            return false;
        }

        // Calculate a Dijkstra fallback using the unvisited portion
        // of the network.
        vector<vector<int>> fallbackGraph = *graph;

        for (uint32_t node = 0; node < nodes.GetN(); node++)
        {
            if (visited[node] && node != current)
            {
                for (uint32_t j = 0; j < nodes.GetN(); j++)
                {
                    fallbackGraph[node][j] = 0;
                    fallbackGraph[j][node] = 0;
                }
            }
        }

        vector<int> fallbackPath = dijkstra(
            fallbackGraph,
            current,
            destinationNode
        );

        if (fallbackPath.size() < 2)
        {
            cerr << "ERROR: Dijkstra fallback could not find a route."
                 << endl;
            return false;
        }

        uint32_t nextHop = static_cast<uint32_t>(fallbackPath[1]);

        // Ask the Python controller to select an available neighbor.
        uint32_t aiNextHop;
        uint64_t aiDecisionId = 0;

        if (controller.GetNextHop(
                current,
                destinationNode,
                neighbors,
                0,
                false,
                0.0,
                aiNextHop,
                aiDecisionId))
        {
            nextHop = aiNextHop;
            cout << "AI selected: Node " << current
                 << " -> Node " << nextHop << endl;
        }
        else
        {
            cout << "Controller unavailable or invalid response. "
                 << "Using Dijkstra: Node " << current
                 << " -> Node " << nextHop << endl;
        }

        path.push_back(nextHop);
        visited[nextHop] = true;
        current = nextHop;

        if (path.size() > nodes.GetN())
        {
            cerr << "ERROR: Route exceeded network size." << endl;
            return false;
        }
    }

    // Remove old host routes to this destination.
    Ipv4StaticRoutingHelper routingHelper;

    for (uint32_t nodeId = 0; nodeId < nodes.GetN(); nodeId++)
    {
        Ptr<Ipv4> ipv4 = nodes.Get(nodeId)->GetObject<Ipv4>();

        Ptr<Ipv4StaticRouting> routing =
            routingHelper.GetStaticRouting(ipv4);

        for (int32_t i = routing->GetNRoutes() - 1; i >= 0; i--)
        {
            Ipv4RoutingTableEntry route = routing->GetRoute(i);

            if (route.IsHost() && route.GetDest() == destination)
                routing->RemoveRoute(i);
        }
    }

    // Install the selected next hop at each forwarding node.
    for (size_t i = 0; i + 1 < path.size(); i++)
    {
        uint32_t currentNode = path[i];
        uint32_t nextNode = path[i + 1];

        LinkInfo* selectedLink = nullptr;

        for (auto& link : *links)
        {
            bool connects =
                (link.nodeA == currentNode && link.nodeB == nextNode) ||
                (link.nodeB == currentNode && link.nodeA == nextNode);

            if (connects && link.linkUp)
            {
                selectedLink = &link;
                break;
            }
        }

        if (!selectedLink)
        {
            cerr << "ERROR: Selected physical link is no longer active."
                 << endl;
            return false;
        }

        uint32_t currentIndex =
            selectedLink->nodeA == currentNode ? 0 : 1;

        uint32_t nextIndex = 1 - currentIndex;

        Ptr<Ipv4> ipv4 = nodes.Get(currentNode)->GetObject<Ipv4>();

        int32_t interfaceIndex =
            ipv4->GetInterfaceForDevice(
                selectedLink->devices.Get(currentIndex)
            );

        if (interfaceIndex < 0)
        {
            cerr << "ERROR: Could not find forwarding interface." << endl;
            return false;
        }

        Ipv4Address gateway =
            selectedLink->interfaces.GetAddress(nextIndex);

        Ptr<Ipv4StaticRouting> routing =
            routingHelper.GetStaticRouting(ipv4);

        routing->AddHostRouteTo(
            destination,
            gateway,
            static_cast<uint32_t>(interfaceIndex)
        );

        cout << "Installed AI route: Node " << currentNode
             << " -> Node " << nextNode << endl;
    }

    cout << "AI route installed: ";

    for (size_t i = 0; i < path.size(); i++)
    {
        cout << path[i];

        if (i + 1 < path.size())
            cout << " -> ";
    }

    cout << endl;

    return true;
}
