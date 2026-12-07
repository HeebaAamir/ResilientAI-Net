#include "failure-manager.h"
#include "../routing/dijkstra.h"

#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/ipv4-global-routing-helper.h"
#include "ns3/ipv4-static-routing-helper.h"

#include <iostream>

using namespace std;
using namespace ns3;

// Handles link failure and updates the source's route using Dijkstra
void FailLink(
    NodeContainer nodes,
    NetDeviceContainer link,
    vector<LinkInfo>* links,
    shared_ptr<vector<vector<int>>> graph,
    uint32_t failedNodeA,
    uint32_t failedNodeB,
    uint32_t sourceNode,
    uint32_t destinationNode,
    Ipv4Address destination
)
{
    // Get the IPv4 objects of both nodes connected by the failed link
    Ptr<Ipv4> ipv4NodeA =
        nodes.Get(failedNodeA)->GetObject<Ipv4>();

    Ptr<Ipv4> ipv4NodeB =
        nodes.Get(failedNodeB)->GetObject<Ipv4>();

    // Find the interface indices associated with the failed link
    uint32_t interfaceA =
        ipv4NodeA->GetInterfaceForDevice(link.Get(0));

    uint32_t interfaceB =
        ipv4NodeB->GetInterfaceForDevice(link.Get(1));

    // Disable both interfaces to simulate the physical link failure
    ipv4NodeA->SetDown(interfaceA);
    ipv4NodeB->SetDown(interfaceB);

    // Mark the failed physical link as down
    for (auto& info : *links)
    {
        if ((info.nodeA == failedNodeA && info.nodeB == failedNodeB) ||
            (info.nodeA == failedNodeB && info.nodeB == failedNodeA))
        {
            info.linkUp = false;
            break;
        }
    }

    cout << "\nLINK FAILURE: Node "
         << failedNodeA << " - Node " << failedNodeB
         << " at " << Simulator::Now().GetSeconds()
         << " seconds\n";

    // Remove the failed link from the graph in both directions
    (*graph)[failedNodeA][failedNodeB] = 0;
    (*graph)[failedNodeB][failedNodeA] = 0;

    // Calculate the shortest available path from source to destination
    vector<int> path =
        dijkstra(*graph, sourceNode, destinationNode);

    // Stop if no valid path to the destination exists
    if (path.size() < 2)
    {
        cout << "ERROR: No valid alternate path found!" << endl;
        return;
    }


    // Remove old destination routes from all nodes
    Ipv4StaticRoutingHelper routingHelper;

    for (uint32_t nodeId = 0; nodeId < nodes.GetN(); nodeId++)
    {
        Ptr<Ipv4> ipv4 = nodes.Get(nodeId)->GetObject<Ipv4>();

        Ptr<Ipv4StaticRouting> staticRouting =
            routingHelper.GetStaticRouting(ipv4);

        for (int32_t i = staticRouting->GetNRoutes() - 1; i >= 0; i--)
        {
            Ipv4RoutingTableEntry route = staticRouting->GetRoute(i);

            if (route.IsHost() && route.GetDest() == destination)
            {
                staticRouting->RemoveRoute(i);
            }
        }
    }

    // Install a next-hop route at every node along the Dijkstra path
    for (size_t i = 0; i + 1 < path.size(); i++)
    {
        uint32_t currentNode = static_cast<uint32_t>(path[i]);
        uint32_t nextHop = static_cast<uint32_t>(path[i + 1]);

        LinkInfo* selectedLink = nullptr;

        // Find the physical link connecting these consecutive nodes
        for (auto& info : *links)
        {
            if (((info.nodeA == currentNode && info.nodeB == nextHop) ||
                 (info.nodeA == nextHop && info.nodeB == currentNode))
                && info.linkUp)
            {
                selectedLink = &info;
                break;
            }
        }

        if (selectedLink == nullptr)
        {
            cout << "ERROR: Active link not found between Node "
                 << currentNode << " and Node " << nextHop << endl;
            return;
        }

        // Identify the device belonging to the forwarding node
        uint32_t currentIndex =
            (selectedLink->nodeA == currentNode) ? 0 : 1;

        uint32_t nextIndex = 1 - currentIndex;

        Ptr<Ipv4> currentIpv4 =
            nodes.Get(currentNode)->GetObject<Ipv4>();

        int32_t interfaceIndex =
            currentIpv4->GetInterfaceForDevice(
                selectedLink->devices.Get(currentIndex)
            );

        if (interfaceIndex < 0)
        {
            cout << "ERROR: Interface not found for Node "
                 << currentNode << endl;
            return;
        }

        // Obtain the next-hop gateway address
        Ipv4Address gateway =
            selectedLink->interfaces.GetAddress(nextIndex);

        // Install the destination route on this forwarding node
        Ptr<Ipv4StaticRouting> staticRouting =
            routingHelper.GetStaticRouting(currentIpv4);

        staticRouting->AddHostRouteTo(
            destination,
            gateway,
            static_cast<uint32_t>(interfaceIndex)
        );

        cout << "Installed next hop: Node "
             << currentNode << " -> Node " << nextHop << endl;
    }

    cout << "Dijkstra routing updated: ";

    for (size_t i = 0; i < path.size(); i++)
    {
        cout << "Node " << path[i];

        if (i + 1 < path.size())
        {
            cout << " -> ";
        }
    }

    cout << endl;

    // Recalculate the global routing tables after the topology change
    Ipv4GlobalRoutingHelper::RecomputeRoutingTables();
}


void ChangeLinkDelay(NetDeviceContainer link, Time newDelay)
{
    Ptr<PointToPointChannel> channel =
        DynamicCast<PointToPointChannel>(
            link.Get(0)->GetChannel()
        );

    channel->SetAttribute("Delay", TimeValue(newDelay));

    cout << "Link delay changed to "
         << newDelay.GetMilliSeconds() << " ms at "
         << Simulator::Now().GetSeconds() << " seconds"
         << endl;
}
