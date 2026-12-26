#include "failure-manager.h"
#include "../routing/dijkstra.h"

#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/error-model.h"


#include <iostream>
#include <algorithm>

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


    // The AI routing protocol reads the updated graph and link state
    // for every forwarding decision. No static routes are installed here.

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

}


void ChangeLinkDelay(NetDeviceContainer link, Time newDelay)
{
    Ptr<PointToPointChannel> channel =
        DynamicCast<PointToPointChannel>(
            link.Get(0)->GetChannel()
        );

    if (!channel)
    {
        cerr << "ERROR: Could not obtain point-to-point channel!"
             << endl;
        return;
    }

    channel->SetAttribute("Delay", TimeValue(newDelay));

    TimeValue actualDelay;
    channel->GetAttribute("Delay", actualDelay);

    cout << "Link " << link.Get(0)->GetNode()->GetId()
         << " <-> " << link.Get(1)->GetNode()->GetId()
         << " | requested delay: " << newDelay.GetMilliSeconds()
         << " ms | actual channel delay: "
         << actualDelay.Get().GetMilliSeconds()
         << " ms | time: " << Simulator::Now().GetSeconds()
         << " seconds" << endl;
}


// Apply packet-level receive errors in both directions of a physical link.
void ApplyLinkPacketLoss(NetDeviceContainer link, double errorRate)
{
    if (errorRate < 0.0 || errorRate > 1.0)
    {
        cerr << "ERROR: Invalid packet error rate: "
             << errorRate << endl;
        return;
    }

    for (uint32_t side = 0; side < 2; side++)
    {
        Ptr<PointToPointNetDevice> device =
            DynamicCast<PointToPointNetDevice>(link.Get(side));

        if (!device)
        {
            cerr << "ERROR: Could not access point-to-point device."
                 << endl;
            return;
        }

        Ptr<RateErrorModel> errorModel =
            CreateObject<RateErrorModel>();

        errorModel->SetUnit(RateErrorModel::ERROR_UNIT_PACKET);
        errorModel->SetRate(errorRate);

        device->SetReceiveErrorModel(errorModel);
    }

    cout << "Link packet error rate set to "
         << errorRate * 100.0 << "% at "
         << Simulator::Now().GetSeconds() << " seconds"
         << endl;
}

// Restore a previously failed and degraded physical link.
void RestoreLink(
    NodeContainer nodes,
    NetDeviceContainer link,
    vector<LinkInfo>* links,
    shared_ptr<vector<vector<int>>> graph,
    uint32_t nodeA,
    uint32_t nodeB
)
{
    Ptr<Ipv4> ipv4A = nodes.Get(nodeA)->GetObject<Ipv4>();
    Ptr<Ipv4> ipv4B = nodes.Get(nodeB)->GetObject<Ipv4>();

    uint32_t interfaceA = ipv4A->GetInterfaceForDevice(link.Get(0));
    uint32_t interfaceB = ipv4B->GetInterfaceForDevice(link.Get(1));

    if (interfaceA == uint32_t(-1) || interfaceB == uint32_t(-1))
    {
        cerr << "ERROR: Cannot restore link interfaces!" << endl;
        return;
    }

    auto it = find_if(links->begin(), links->end(),
        [nodeA, nodeB](const LinkInfo& info) {
            return (info.nodeA == nodeA && info.nodeB == nodeB) ||
                   (info.nodeA == nodeB && info.nodeB == nodeA);
        });

    if (it == links->end())
    {
        cerr << "ERROR: Link not found in LinkInfo!" << endl;
        return;
    }

    ipv4A->SetUp(interfaceA);
    ipv4B->SetUp(interfaceB);

    (*graph)[nodeA][nodeB] = it->weight;
    (*graph)[nodeB][nodeA] = it->weight;
    it->linkUp = true;

    Ptr<PointToPointChannel> channel =
        DynamicCast<PointToPointChannel>(link.Get(0)->GetChannel());

    if (channel)
        channel->SetAttribute("Delay", TimeValue(MilliSeconds(2)));

    for (uint32_t side = 0; side < 2; side++)
    {
        Ptr<PointToPointNetDevice> device =
            DynamicCast<PointToPointNetDevice>(link.Get(side));
        if (device)
            device->SetReceiveErrorModel(nullptr);
    }

    cout << "\nLINK RESTORED: Node " << nodeA << " - Node " << nodeB
         << " at " << Simulator::Now().GetSeconds() << " seconds\n";
}
