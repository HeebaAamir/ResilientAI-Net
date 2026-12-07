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
LinkInfo* selectedLink = nullptr;

for (auto& link : *links)
{
    if ((link.nodeA == sourceNode && link.nodeB == nextHop) ||
        (link.nodeB == sourceNode && link.nodeA == nextHop))
    {
        selectedLink = &link;
        break;
    }
}

if (selectedLink == nullptr)
{
    cout << "ERROR: Selected next-hop link not found!" << endl;
    return;
}

// Determine which device and interface belong to the source
uint32_t sourceIndex =
    (selectedLink->nodeA == sourceNode) ? 0 : 1;

uint32_t nextHopIndex = 1 - sourceIndex;

// Get the source node's IPv4 interface
Ptr<Ipv4> sourceIpv4 =
    nodes.Get(sourceNode)->GetObject<Ipv4>();

int32_t interfaceIndex =
    sourceIpv4->GetInterfaceForDevice(
        selectedLink->devices.Get(sourceIndex)
    );

if (interfaceIndex < 0)
{
    cout << "ERROR: Source interface not found!" << endl;
    return;
}

// Get the next hop's IP address
Ipv4Address gateway =
    selectedLink->interfaces.GetAddress(nextHopIndex);

// Install the Dijkstra-selected next-hop route
Ipv4StaticRoutingHelper routingHelper;

Ptr<Ipv4StaticRouting> staticRouting =
    routingHelper.GetStaticRouting(sourceIpv4);

for (int32_t i = staticRouting->GetNRoutes() - 1; i >= 0; i--)
{
    Ipv4RoutingTableEntry route = staticRouting->GetRoute(i);

    if (route.IsHost() && route.GetDest() == destination)
    {
        staticRouting->RemoveRoute(i);
    }
}

staticRouting->AddHostRouteTo(
    destination,
    gateway,
    static_cast<uint32_t>(interfaceIndex)
);

cout << "Installed next hop: Node " << sourceNode
     << " -> Node " << nextHop << endl;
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
