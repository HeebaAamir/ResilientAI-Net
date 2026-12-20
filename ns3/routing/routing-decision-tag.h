#ifndef ROUTING_DECISION_TAG_H
#define ROUTING_DECISION_TAG_H

#include "ns3/tag.h"

#include <cstdint>
#include <ostream>

class RoutingDecisionTag : public ns3::Tag
{
public:
    RoutingDecisionTag();

    static ns3::TypeId GetTypeId();
    ns3::TypeId GetInstanceTypeId() const override;

    uint32_t GetSerializedSize() const override;
    void Serialize(ns3::TagBuffer buffer) const override;
    void Deserialize(ns3::TagBuffer buffer) override;
    void Print(std::ostream& os) const override;

    void Set(
        uint64_t decisionId,
        uint32_t previousNode,
        uint32_t selectedNextHop,
        uint32_t destinationNode,
        uint64_t visitedNodes
    );

    uint64_t GetDecisionId() const;
    uint32_t GetPreviousNode() const;
    uint32_t GetSelectedNextHop() const;
    uint32_t GetDestinationNode() const;
    uint64_t GetVisitedNodes() const;

private:
    uint64_t m_decisionId;
    uint32_t m_previousNode;
    uint32_t m_selectedNextHop;
    uint32_t m_destinationNode;
    uint64_t m_visitedNodes;
};

#endif
