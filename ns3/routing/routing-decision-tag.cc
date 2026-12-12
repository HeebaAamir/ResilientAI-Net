#include "routing-decision-tag.h"

NS_OBJECT_ENSURE_REGISTERED(RoutingDecisionTag);

RoutingDecisionTag::RoutingDecisionTag()
    : m_decisionId(0),
      m_previousNode(0),
      m_selectedNextHop(0),
      m_destinationNode(0)
{
}

ns3::TypeId
RoutingDecisionTag::GetTypeId()
{
    static ns3::TypeId tid =
        ns3::TypeId("RoutingDecisionTag")
            .SetParent<ns3::Tag>()
            .AddConstructor<RoutingDecisionTag>();

    return tid;
}

ns3::TypeId
RoutingDecisionTag::GetInstanceTypeId() const
{
    return GetTypeId();
}

uint32_t
RoutingDecisionTag::GetSerializedSize() const
{
    return 20;
}

void
RoutingDecisionTag::Serialize(ns3::TagBuffer buffer) const
{
    buffer.WriteU64(m_decisionId);
    buffer.WriteU32(m_previousNode);
    buffer.WriteU32(m_selectedNextHop);
    buffer.WriteU32(m_destinationNode);
}

void
RoutingDecisionTag::Deserialize(ns3::TagBuffer buffer)
{
    m_decisionId = buffer.ReadU64();
    m_previousNode = buffer.ReadU32();
    m_selectedNextHop = buffer.ReadU32();
    m_destinationNode = buffer.ReadU32();
}

void
RoutingDecisionTag::Print(std::ostream& os) const
{
    os << "decision=" << m_decisionId
       << " previous=" << m_previousNode
       << " next=" << m_selectedNextHop
       << " destination=" << m_destinationNode;
}

void
RoutingDecisionTag::Set(
    uint64_t decisionId,
    uint32_t previousNode,
    uint32_t selectedNextHop,
    uint32_t destinationNode
)
{
    m_decisionId = decisionId;
    m_previousNode = previousNode;
    m_selectedNextHop = selectedNextHop;
    m_destinationNode = destinationNode;
}

uint64_t
RoutingDecisionTag::GetDecisionId() const
{
    return m_decisionId;
}

uint32_t
RoutingDecisionTag::GetPreviousNode() const
{
    return m_previousNode;
}

uint32_t
RoutingDecisionTag::GetSelectedNextHop() const
{
    return m_selectedNextHop;
}

uint32_t
RoutingDecisionTag::GetDestinationNode() const
{
    return m_destinationNode;
}
