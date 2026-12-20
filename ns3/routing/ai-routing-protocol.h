#ifndef AI_ROUTING_PROTOCOL_H
#define AI_ROUTING_PROTOCOL_H

#include "../network/network-types.h"
#include "../controller/controller-client.h"

#include "ns3/ipv4-routing-protocol.h"
#include "ns3/ipv4-routing-helper.h"
#include "ns3/ipv4.h"
#include "ns3/ipv4-route.h"
#include "ns3/node.h"

#include <memory>
#include <map>
#include <vector>

class AiRoutingProtocol : public ns3::Ipv4RoutingProtocol
{
public:
    AiRoutingProtocol(
        uint32_t nodeId,
        std::shared_ptr<std::vector<LinkInfo>> links,
        std::shared_ptr<std::vector<std::vector<int>>> graph,
        std::shared_ptr<ControllerClient> controller,
        bool useAiRouting,
        std::shared_ptr<MainFlowConfig> flowConfig
    );

    static ns3::TypeId GetTypeId();

    ns3::Ptr<ns3::Ipv4Route> RouteOutput(
        ns3::Ptr<ns3::Packet> packet,
        const ns3::Ipv4Header& header,
        ns3::Ptr<ns3::NetDevice> outputDevice,
        ns3::Socket::SocketErrno& socketError
    ) override;

    bool RouteInput(
        ns3::Ptr<const ns3::Packet> packet,
        const ns3::Ipv4Header& header,
        ns3::Ptr<const ns3::NetDevice> inputDevice,
        const UnicastForwardCallback& unicastCallback,
        const MulticastForwardCallback& multicastCallback,
        const LocalDeliverCallback& localCallback,
        const ErrorCallback& errorCallback
    ) override;

    void NotifyInterfaceUp(uint32_t interface) override;
    void NotifyInterfaceDown(uint32_t interface) override;
    void NotifyAddAddress(
        uint32_t interface,
        ns3::Ipv4InterfaceAddress address
    ) override;
    void NotifyRemoveAddress(
        uint32_t interface,
        ns3::Ipv4InterfaceAddress address
    ) override;

    void SetIpv4(ns3::Ptr<ns3::Ipv4> ipv4) override;

    void PrintRoutingTable(
        ns3::Ptr<ns3::OutputStreamWrapper> stream,
        ns3::Time::Unit unit = ns3::Time::S
    ) const override;

private:
    bool IsLocalAddress(ns3::Ipv4Address address) const;
    int32_t FindLocalInterface(ns3::Ipv4Address address) const;
    int FindDestinationNode(ns3::Ipv4Address address) const;

    ns3::Ptr<ns3::Ipv4Route> SelectRoute(
        ns3::Ipv4Address destination,
        ns3::Ptr<const ns3::NetDevice> inputDevice,
        ns3::Ptr<ns3::NetDevice> requestedOutputDevice,
        uint64_t previousDecisionId,
        bool trackFeedback,
        uint64_t visitedNodes,
        uint64_t& decisionId,
        uint32_t& selectedNextHop,
        uint32_t& selectedLinkId
    );

    uint32_t m_nodeId;
    ns3::Ptr<ns3::Ipv4> m_ipv4;

    std::shared_ptr<std::vector<LinkInfo>> m_links;
    std::shared_ptr<std::vector<std::vector<int>>> m_graph;
    std::shared_ptr<ControllerClient> m_controller;
    std::shared_ptr<MainFlowConfig> m_flowConfig;
    bool m_useAiRouting;
    std::map<uint64_t, uint32_t> m_decisionLinks;
};

class AiRoutingHelper : public ns3::Ipv4RoutingHelper
{
public:
    AiRoutingHelper(
        std::shared_ptr<std::vector<LinkInfo>> links,
        std::shared_ptr<std::vector<std::vector<int>>> graph,
        std::shared_ptr<ControllerClient> controller,
        bool useAiRouting,
        std::shared_ptr<MainFlowConfig> flowConfig
    );

    AiRoutingHelper* Copy() const override;

    ns3::Ptr<ns3::Ipv4RoutingProtocol> Create(
        ns3::Ptr<ns3::Node> node
    ) const override;

private:
    std::shared_ptr<std::vector<LinkInfo>> m_links;
    std::shared_ptr<std::vector<std::vector<int>>> m_graph;
    std::shared_ptr<ControllerClient> m_controller;
    bool m_useAiRouting;
    std::shared_ptr<MainFlowConfig> m_flowConfig;
};

#endif
