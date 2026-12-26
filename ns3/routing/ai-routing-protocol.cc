#include "ai-routing-protocol.h"
#include "dijkstra.h"

#include "routing-decision-tag.h"
#include "../metrics/metrics.h"
#include "ns3/udp-header.h"
#include "ns3/point-to-point-module.h"

#include "ns3/log.h"
#include "ns3/net-device.h"
#include "ns3/output-stream-wrapper.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"

#include <algorithm>
#include <iostream>

using namespace ns3;
using namespace std;

namespace
{
bool IsNodeVisited(uint64_t visitedNodes, uint32_t node)
{
    return node >= 64 ||
           (visitedNodes & (uint64_t{1} << node)) != 0;
}

uint64_t MarkNodeVisited(uint64_t visitedNodes, uint32_t node)
{
    if (node >= 64)
        return visitedNodes;

    return visitedNodes | (uint64_t{1} << node);
}
}

NS_LOG_COMPONENT_DEFINE("AiRoutingProtocol");
NS_OBJECT_ENSURE_REGISTERED(AiRoutingProtocol);

TypeId
AiRoutingProtocol::GetTypeId()
{
    static TypeId tid = TypeId("AiRoutingProtocol")
        .SetParent<Ipv4RoutingProtocol>()
        .SetGroupName("Internet");
    return tid;
}

AiRoutingProtocol::AiRoutingProtocol(
    uint32_t nodeId,
    shared_ptr<vector<LinkInfo>> links,
    shared_ptr<vector<vector<int>>> graph,
    shared_ptr<ControllerClient> controller,
    bool useAiRouting,
    shared_ptr<MainFlowConfig> flowConfig
)
    : m_nodeId(nodeId),
      m_links(links),
      m_graph(graph),
      m_controller(controller),
      m_flowConfig(flowConfig),
      m_useAiRouting(useAiRouting)
{
}

void
AiRoutingProtocol::SetIpv4(Ptr<Ipv4> ipv4)
{
    m_ipv4 = ipv4;
}

bool
AiRoutingProtocol::IsLocalAddress(Ipv4Address address) const
{
    if (!m_ipv4)
        return false;

    for (uint32_t i = 0; i < m_ipv4->GetNInterfaces(); ++i)
    {
        for (uint32_t j = 0; j < m_ipv4->GetNAddresses(i); ++j)
        {
            if (m_ipv4->GetAddress(i, j).GetLocal() == address)
                return true;
        }
    }

    return false;
}

int32_t
AiRoutingProtocol::FindLocalInterface(Ipv4Address address) const
{
    if (!m_ipv4)
        return -1;

    for (uint32_t i = 0; i < m_ipv4->GetNInterfaces(); ++i)
    {
        for (uint32_t j = 0; j < m_ipv4->GetNAddresses(i); ++j)
        {
            if (m_ipv4->GetAddress(i, j).GetLocal() == address)
                return static_cast<int32_t>(i);
        }
    }

    return -1;
}

int
AiRoutingProtocol::FindDestinationNode(Ipv4Address address) const
{
    for (const auto& link : *m_links)
    {
        if (link.interfaces.GetAddress(0) == address)
            return static_cast<int>(link.nodeA);

        if (link.interfaces.GetAddress(1) == address)
            return static_cast<int>(link.nodeB);
    }

    return -1;
}

Ptr<Ipv4Route>
AiRoutingProtocol::SelectRoute(
    Ipv4Address destination,
    Ptr<const NetDevice> inputDevice,
    Ptr<NetDevice> requestedOutputDevice,
    uint64_t previousDecisionId,
    bool trackFeedback,
    uint64_t visitedNodes,
    uint64_t& decisionId,
    uint32_t& selectedNextHop,
    uint32_t& selectedLinkId
)
{
    decisionId = 0;
    selectedNextHop = UINT32_MAX;
    selectedLinkId = UINT32_MAX;

    if (!m_ipv4 || !m_links || !m_graph)
        return nullptr;

    int destinationNode = FindDestinationNode(destination);

    if (destinationNode < 0 ||
        static_cast<uint32_t>(destinationNode) == m_nodeId)
        return nullptr;

    vector<NeighborInfo> neighbors;

    // Remaining paths must not pass through any previously visited node.
    auto remainingGraph = *m_graph;

    for (uint32_t node = 0; node < remainingGraph.size(); ++node)
    {
        if (!IsNodeVisited(visitedNodes, node))
            continue;

        for (uint32_t j = 0; j < remainingGraph.size(); ++j)
        {
            remainingGraph[node][j] = 0;
            remainingGraph[j][node] = 0;
        }
    }

    for (const auto& link : *m_links)
    {
        if (!link.linkUp)
            continue;

        uint32_t neighbor;
        uint32_t localIndex;

        if (link.nodeA == m_nodeId)
        {
            neighbor = link.nodeB;
            localIndex = 0;
        }
        else if (link.nodeB == m_nodeId)
        {
            neighbor = link.nodeA;
            localIndex = 1;
        }
        else
        {
            continue;
        }

        Ptr<NetDevice> localDevice = link.devices.Get(localIndex);

        if (inputDevice && localDevice == inputDevice)
            continue;

        if (requestedOutputDevice &&
            localDevice != requestedOutputDevice)
            continue;

        int32_t interface =
            m_ipv4->GetInterfaceForDevice(localDevice);

        if (interface < 0 ||
            !m_ipv4->IsUp(static_cast<uint32_t>(interface)))
            continue;

        // A packet must never revisit a node it has already traversed.
        if (IsNodeVisited(visitedNodes, neighbor))
            continue;

        // Calculate the remaining path cost through this neighbor.
        int firstEdgeCost = (*m_graph)[m_nodeId][neighbor];

        if (firstEdgeCost <= 0)
            continue;

        vector<int> remainingPath =
            dijkstra(remainingGraph, static_cast<int>(neighbor), destinationNode);

        if (remainingPath.empty())
            continue;

        int totalPathCost = firstEdgeCost;

        for (size_t i = 1; i < remainingPath.size(); ++i)
        {
            totalPathCost +=
                (*m_graph)[remainingPath[i - 1]][remainingPath[i]];
        }

        // Read the latest interval measurements for this physical link.
        double delayMs = -1.0;
        double lossRate = -1.0;

        auto metricsIt = completedLinkMetrics.find(link.linkId);

        if (metricsIt != completedLinkMetrics.end())
        {
            const LinkMetrics& metrics = metricsIt->second;

            if (metrics.delaySamples > 0)
            {
                delayMs =
                    metrics.delaySumMs / metrics.delaySamples;
            }

            uint64_t totalDrops =
                metrics.droppedPackets + metrics.queueDroppedPackets;

            if (metrics.txPackets > 0)
            {
                lossRate = std::min(
                    1.0,
                    static_cast<double>(totalDrops) /
                        metrics.txPackets
                );
            }
        }

        // Measure queue occupancy at both ends of this physical link.
        uint32_t queueOccupancy = 0;

        for (uint32_t side = 0; side < 2; ++side)
        {
            Ptr<PointToPointNetDevice> device =
                DynamicCast<PointToPointNetDevice>(
                    link.devices.Get(side)
                );

            if (device && device->GetQueue())
            {
                queueOccupancy += device->GetQueue()->GetNPackets();
            }
        }

        neighbors.push_back({
            neighbor,
            delayMs,
            lossRate,
            queueOccupancy,
            totalPathCost,
            link.linkId,
            static_cast<double>(link.weight)
        });
    }

    if (neighbors.empty())
    {
        // Complete the preceding Q-learning transition as a terminal failure.
        if (m_useAiRouting &&
            previousDecisionId != 0 &&
            m_controller && m_controller->IsConnected())
        {
            uint32_t ignoredNextHop = UINT32_MAX;

            m_controller->GetNextHop(
                m_nodeId,
                static_cast<uint32_t>(destinationNode),
                neighbors,
                previousDecisionId,
                trackFeedback,
                Simulator::Now().GetSeconds(),
                ignoredNextHop,
                decisionId
            );
        }

        return nullptr;
    }

    uint32_t nextHop = UINT32_MAX;
    bool controllerSelected = false;

    if (m_useAiRouting &&
        m_controller && m_controller->IsConnected())
    {
        controllerSelected = m_controller->GetNextHop(
            m_nodeId,
            static_cast<uint32_t>(destinationNode),
            neighbors,
            previousDecisionId,
            trackFeedback,
            Simulator::Now().GetSeconds(),
            nextHop,
            decisionId
        );
    }

    if (!controllerSelected)
    {
        // Exclude the incoming link so fallback routing cannot
        // immediately send a packet back to the previous node.
        auto fallbackGraph = *m_graph;

        for (uint32_t node = 0; node < fallbackGraph.size(); ++node)
        {
            if (!IsNodeVisited(visitedNodes, node) || node == m_nodeId)
                continue;

            for (uint32_t j = 0; j < fallbackGraph.size(); ++j)
            {
                fallbackGraph[node][j] = 0;
                fallbackGraph[j][node] = 0;
            }
        }

        if (inputDevice)
        {
            for (const auto& link : *m_links)
            {
                if (link.nodeA == m_nodeId &&
                    link.devices.Get(0) == inputDevice)
                {
                    fallbackGraph[m_nodeId][link.nodeB] = 0;
                    fallbackGraph[link.nodeB][m_nodeId] = 0;
                    break;
                }

                if (link.nodeB == m_nodeId &&
                    link.devices.Get(1) == inputDevice)
                {
                    fallbackGraph[m_nodeId][link.nodeA] = 0;
                    fallbackGraph[link.nodeA][m_nodeId] = 0;
                    break;
                }
            }
        }

        vector<int> path = dijkstra(
            fallbackGraph,
            static_cast<int>(m_nodeId),
            destinationNode
        );

        if (path.size() < 2)
            return nullptr;

        nextHop = static_cast<uint32_t>(path[1]);

        if (m_useAiRouting)
        {
            cout << "[AI ROUTING] Node " << m_nodeId
                 << " using Dijkstra fallback; next hop "
                 << nextHop << endl;
        }
        else
        {
            cout << "[DIJKSTRA ROUTING] Node " << m_nodeId
                 << " selected next hop "
                 << nextHop << endl;
        }
    }
    else
    {
        cout << "[AI ROUTING] Node " << m_nodeId
             << " controller selected next hop "
             << nextHop << endl;
    }

    selectedNextHop = nextHop;

    for (const auto& link : *m_links)
    {
        if (!link.linkUp)
            continue;

        uint32_t localIndex;
        uint32_t remoteIndex;

        if (link.nodeA == m_nodeId && link.nodeB == nextHop)
        {
            localIndex = 0;
            remoteIndex = 1;
        }
        else if (link.nodeB == m_nodeId && link.nodeA == nextHop)
        {
            localIndex = 1;
            remoteIndex = 0;
        }
        else
        {
            continue;
        }

        Ptr<NetDevice> device = link.devices.Get(localIndex);

        if (inputDevice && device == inputDevice)
            continue;

        if (requestedOutputDevice && device != requestedOutputDevice)
            continue;

        int32_t interface = m_ipv4->GetInterfaceForDevice(device);

        if (interface < 0 ||
            !m_ipv4->IsUp(static_cast<uint32_t>(interface)))
            continue;

        Ptr<Ipv4Route> route = Create<Ipv4Route>();

        route->SetDestination(destination);
        route->SetGateway(link.interfaces.GetAddress(remoteIndex));
        route->SetSource(
            m_ipv4->GetAddress(
                static_cast<uint32_t>(interface), 0
            ).GetLocal()
        );
        route->SetOutputDevice(device);
        selectedLinkId = link.linkId;

        return route;
    }

    return nullptr;
}

Ptr<Ipv4Route>
AiRoutingProtocol::RouteOutput(
    Ptr<Packet> packet,
    const Ipv4Header& header,
    Ptr<NetDevice> outputDevice,
    Socket::SocketErrno& socketError
)
{
    if (IsLocalAddress(header.GetDestination()))
    {
        socketError = Socket::ERROR_NOTERROR;
        return nullptr;
    }

    uint64_t decisionId = 0;
    uint32_t selectedNextHop = UINT32_MAX;
    uint32_t selectedLinkId = UINT32_MAX;

    // RouteOutput runs before UDP adds its header to the packet.
    // Identify the main request and reverse-direction echo reply by endpoints.
    bool isMainRequest =
        header.GetProtocol() == 17 &&
        m_flowConfig &&
        m_nodeId == m_flowConfig->sourceNode &&
        m_flowConfig->serverAddressSet &&
        header.GetDestination() == m_flowConfig->serverAddress;

    bool isMainReply =
        header.GetProtocol() == 17 &&
        m_flowConfig &&
        m_nodeId == m_flowConfig->destinationNode &&
        FindDestinationNode(header.GetDestination()) ==
            static_cast<int>(m_flowConfig->sourceNode);

    bool trackFeedback = isMainRequest || isMainReply;

    uint64_t visitedNodes =
        trackFeedback ? MarkNodeVisited(0, m_nodeId) : 0;

    Ptr<Ipv4Route> route = SelectRoute(
        header.GetDestination(),
        nullptr,
        outputDevice,
        0,
        trackFeedback,
        visitedNodes,
        decisionId,
        selectedNextHop,
        selectedLinkId
    );

    if (!route)
    {
        socketError = Socket::ERROR_NOROUTETOHOST;
        return nullptr;
    }

    // Preserve packet history for the main UDP flow, including Dijkstra fallback.
    if (trackFeedback)
    {
        int destinationNode =
            FindDestinationNode(header.GetDestination());

        if (destinationNode >= 0)
        {
            if (decisionId != 0 && selectedLinkId != UINT32_MAX)
            {
                m_decisionLinks[decisionId] = selectedLinkId;
            }

            RoutingDecisionTag tag;
            tag.Set(
                decisionId,
                m_nodeId,
                selectedNextHop,
                static_cast<uint32_t>(destinationNode),
                visitedNodes
            );
            packet->AddPacketTag(tag);

            cout << "[ROUTING TAG] Node " << m_nodeId
                 << " decision " << decisionId
                 << " -> next hop " << selectedNextHop
                 << " visited mask " << visitedNodes
                 << endl;
        }
    }

    socketError = Socket::ERROR_NOTERROR;
    return route;
}

bool
AiRoutingProtocol::RouteInput(
    Ptr<const Packet> packet,
    const Ipv4Header& header,
    Ptr<const NetDevice> inputDevice,
    const UnicastForwardCallback& unicastCallback,
    const MulticastForwardCallback& multicastCallback,
    const LocalDeliverCallback& localCallback,
    const ErrorCallback& errorCallback
)
{
    bool trackedPacket = false;

    // Track only the main UDP echo flow in either direction.
    // Endpoint ownership prevents unrelated probe traffic from being tracked.
    if (header.GetProtocol() == 17 && m_flowConfig)
    {
        UdpHeader udpHeader;

        if (packet->PeekHeader(udpHeader))
        {
            int sourceNode = FindDestinationNode(header.GetSource());
            int destinationNode =
                FindDestinationNode(header.GetDestination());

            bool isMainRequest =
                sourceNode == static_cast<int>(m_flowConfig->sourceNode) &&
                destinationNode ==
                    static_cast<int>(m_flowConfig->destinationNode) &&
                udpHeader.GetDestinationPort() == 9;

            bool isMainReply =
                sourceNode ==
                    static_cast<int>(m_flowConfig->destinationNode) &&
                destinationNode ==
                    static_cast<int>(m_flowConfig->sourceNode) &&
                udpHeader.GetSourcePort() == 9;

            trackedPacket = isMainRequest || isMainReply;
        }
    }

    RoutingDecisionTag previousTag;
    bool hasPreviousTag =
        trackedPacket && packet->PeekPacketTag(previousTag);

    uint64_t visitedNodes =
        trackedPacket && hasPreviousTag
            ? previousTag.GetVisitedNodes()
            : 0;

    if (trackedPacket)
    {
        visitedNodes = MarkNodeVisited(visitedNodes, m_nodeId);
    }

    // Final delivery at the destination.
    if (IsLocalAddress(header.GetDestination()))
    {
        if (m_useAiRouting &&
            hasPreviousTag &&
            previousTag.GetDecisionId() != 0 &&
            previousTag.GetSelectedNextHop() == m_nodeId &&
            previousTag.GetDestinationNode() == m_nodeId &&
            m_controller && m_controller->IsConnected())
        {
            bool acknowledged = m_controller->SendFeedback(
                previousTag.GetDecisionId(),
                previousTag.GetPreviousNode(),
                previousTag.GetSelectedNextHop(),
                previousTag.GetDestinationNode(),
                true
            );

            if (acknowledged)
            {
                cout << "[FEEDBACK] Final delivery acknowledged for decision "
                     << previousTag.GetDecisionId() << endl;
            }
        }

        int32_t interface =
            FindLocalInterface(header.GetDestination());

        if (interface < 0)
        {
            errorCallback(
                packet,
                header,
                Socket::ERROR_NOROUTETOHOST
            );
            return true;
        }

        localCallback(
            packet,
            header,
            static_cast<uint32_t>(interface)
        );
        return true;
    }

    // Arrival here confirms the preceding hop succeeded.
    if (m_useAiRouting &&
        hasPreviousTag &&
        previousTag.GetDecisionId() != 0 &&
        previousTag.GetSelectedNextHop() == m_nodeId &&
        m_controller && m_controller->IsConnected())
    {
        bool acknowledged = m_controller->SendFeedback(
            previousTag.GetDecisionId(),
            previousTag.GetPreviousNode(),
            previousTag.GetSelectedNextHop(),
            previousTag.GetDestinationNode(),
            false
        );

        if (acknowledged)
        {
            cout << "[FEEDBACK] Successful hop "
                 << previousTag.GetPreviousNode()
                 << " -> " << m_nodeId
                 << " for decision "
                 << previousTag.GetDecisionId()
                 << endl;
        }
    }

    uint64_t decisionId = 0;
    uint32_t selectedNextHop = UINT32_MAX;
    uint32_t selectedLinkId = UINT32_MAX;

    Ptr<Ipv4Route> route = SelectRoute(
        header.GetDestination(),
        inputDevice,
        nullptr,
        hasPreviousTag ? previousTag.GetDecisionId() : 0,
        trackedPacket,
        visitedNodes,
        decisionId,
        selectedNextHop,
        selectedLinkId
    );

    if (!route)
    {
        errorCallback(
            packet,
            header,
            Socket::ERROR_NOROUTETOHOST
        );
        return true;
    }

    if (trackedPacket)
    {
        Ptr<Packet> forwardedPacket = packet->Copy();

        RoutingDecisionTag oldTag;
        forwardedPacket->RemovePacketTag(oldTag);

        // Preserve the visited history across both AI and Dijkstra decisions.
        int destinationNode =
            FindDestinationNode(header.GetDestination());

        if (destinationNode >= 0)
        {
            if (decisionId != 0 && selectedLinkId != UINT32_MAX)
            {
                m_decisionLinks[decisionId] = selectedLinkId;
            }

            RoutingDecisionTag newTag;
            newTag.Set(
                decisionId,
                m_nodeId,
                selectedNextHop,
                static_cast<uint32_t>(destinationNode),
                visitedNodes
            );

            forwardedPacket->AddPacketTag(newTag);
        }

        unicastCallback(route, forwardedPacket, header);
    }
    else
    {
        unicastCallback(route, packet, header);
    }

    return true;
}

void
AiRoutingProtocol::NotifyInterfaceUp(uint32_t interface)
{
}

void
AiRoutingProtocol::NotifyInterfaceDown(uint32_t interface)
{
    if (!m_ipv4 || !m_links)
    {
        return;
    }

    ns3::Ptr<ns3::NetDevice> downDevice =
        m_ipv4->GetNetDevice(interface);

    if (!downDevice)
    {
        return;
    }

    for (const auto& link : *m_links)
    {
        for (uint32_t side = 0; side < 2; ++side)
        {
            if (link.devices.Get(side) == downDevice)
            {
                uint32_t peer =
                    (side == 0) ? link.nodeB : link.nodeA;

                std::cout
                    << "[LINK DOWN] node=" << m_nodeId
                    << " interface=" << interface
                    << " link_id=" << link.linkId
                    << " peer=" << peer
                    << std::endl;

                return;
            }
        }
    }
}

void
AiRoutingProtocol::NotifyAddAddress(
    uint32_t interface,
    Ipv4InterfaceAddress address
)
{
}

void
AiRoutingProtocol::NotifyRemoveAddress(
    uint32_t interface,
    Ipv4InterfaceAddress address
)
{
}

void
AiRoutingProtocol::PrintRoutingTable(
    Ptr<OutputStreamWrapper> stream,
    Time::Unit unit
) const
{
    *stream->GetStream()
        << "AI routing protocol on node " << m_nodeId << endl;
}

AiRoutingHelper::AiRoutingHelper(
    shared_ptr<vector<LinkInfo>> links,
    shared_ptr<vector<vector<int>>> graph,
    shared_ptr<ControllerClient> controller,
    bool useAiRouting,
    shared_ptr<MainFlowConfig> flowConfig
)
    : m_links(links),
      m_graph(graph),
      m_controller(controller),
      m_useAiRouting(useAiRouting),
      m_flowConfig(flowConfig)
{
}

AiRoutingHelper*
AiRoutingHelper::Copy() const
{
    return new AiRoutingHelper(
        m_links, m_graph, m_controller, m_useAiRouting, m_flowConfig
    );
}

Ptr<Ipv4RoutingProtocol>
AiRoutingHelper::Create(Ptr<Node> node) const
{
    return CreateObject<AiRoutingProtocol>(
        node->GetId(),
        m_links,
        m_graph,
        m_controller,
        m_useAiRouting,
        m_flowConfig
    );
}
