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

    // The second node in the path is the next hop
    uint32_t nextHop = path[1];

    // Find the physical link connecting the source to the selected next hop
    const LinkInfo* selectedLink = nullptr;

    for (const auto& candidate : *links)
    {
        if ((candidate.nodeA == sourceNode &&
             candidate.nodeB == nextHop) ||
            (candidate.nodeA == nextHop &&
             candidate.nodeB == sourceNode))
        {
            selectedLink = &candidate;
            break;
        }
    }

    // Stop if the required outgoing link cannot be found
    if (selectedLink == nullptr)
    {
        cout << "ERROR: Link to selected next hop was not found!"
             << endl;
        return;
    }

    // Determine which device and IP interface belong to the source node
    uint32_t sourceIndex =
        (selectedLink->nodeA == sourceNode) ? 0 : 1;

    uint32_t nextHopIndex = 1 - sourceIndex;

    // Get the IPv4 object of the source node
    Ptr<Ipv4> ipv4Source =
        nodes.Get(sourceNode)->GetObject<Ipv4>();

    // Find the outgoing interface on the source node
    uint32_t newInterface =
        ipv4Source->GetInterfaceForDevice(
            selectedLink->devices.Get(sourceIndex)
        );

    // Get the gateway IP address of the next-hop node
    Ipv4Address gateway =
        selectedLink->interfaces.GetAddress(nextHopIndex);

    // Access the static routing table of the source node
    Ipv4StaticRoutingHelper routingHelper;

    Ptr<Ipv4StaticRouting> staticSource =
        routingHelper.GetStaticRouting(ipv4Source);

    // Remove the previous host route to the destination
    for (uint32_t i = staticSource->GetNRoutes(); i > 0; )
    {
        --i;

        Ipv4RoutingTableEntry route =
            staticSource->GetRoute(i);

        if (route.IsHost() && route.GetDest() == destination)
        {
            staticSource->RemoveRoute(i);
            break;
        }
    }

    // Install a new route through the next hop selected by Dijkstra
    staticSource->AddHostRouteTo(
        destination,
        gateway,
        newInterface
    );

    // Display every node in the complete selected route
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
