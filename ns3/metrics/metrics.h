#ifndef METRICS_H
#define METRICS_H

#include "../network/network-types.h"

#include "ns3/core-module.h"
#include "ns3/flow-monitor-module.h"
#include "ns3/ipv4-flow-classifier.h"

#include <map>
#include <string>
#include <utility>

extern std::map<uint32_t, LinkMetrics> linkMetrics;
extern std::map<uint32_t, LinkMetrics> completedLinkMetrics;
extern std::map<std::pair<uint32_t, uint64_t>, ns3::Time> linkTxTimes;

void LinkTx(uint32_t id, ns3::Ptr<const ns3::Packet> packet);
void LinkRx(uint32_t id, ns3::Ptr<const ns3::Packet> packet);
void LinkDrop(uint32_t id, ns3::Ptr<const ns3::Packet> packet);
void LinkQueueDrop(uint32_t id, ns3::Ptr<const ns3::Packet> packet);
void InitializeLinkQueueTracking(uint32_t id, uint32_t initialPackets);
void LinkQueueEnqueue(uint32_t id, ns3::Ptr<const ns3::Packet> packet);
void LinkQueueDequeue(uint32_t id, ns3::Ptr<const ns3::Packet> packet);

void CollectMetrics(
    ns3::Ptr<ns3::FlowMonitor> monitor,
    ns3::Ptr<ns3::Ipv4FlowClassifier> classifier,
    double failureTime,
    uint32_t failureNodeA,
    uint32_t failureNodeB,
    double secondFailureTime,
    uint32_t secondFailureNodeA,
    uint32_t secondFailureNodeB,
    uint32_t runId,
    double simulationEndTime,
    double trafficInterval
);

void CollectLinkMetrics(
    std::vector<LinkInfo>* links,
    uint32_t runId,
    double simulationEndTime,
    double failureTime,
    uint32_t failureNodeA,
    uint32_t failureNodeB,
    double secondFailureTime,
    uint32_t secondFailureNodeA,
    uint32_t secondFailureNodeB
);

uint32_t GetNextRunId(const std::string& filename);

#endif

