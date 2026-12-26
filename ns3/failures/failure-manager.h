#ifndef FAILURE_MANAGER_H
#define FAILURE_MANAGER_H

#include "../network/network-types.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"

#include <vector>
#include <memory>

void FailLink(
    ns3::NodeContainer nodes,
    ns3::NetDeviceContainer link,
    std::vector<LinkInfo>* links,
    std::shared_ptr<std::vector<std::vector<int>>> graph,
    uint32_t failedNodeA,
    uint32_t failedNodeB,
    uint32_t sourceNode,
    uint32_t destinationNode,
    ns3::Ipv4Address destination
);

void RestoreLink(
    ns3::NodeContainer nodes,
    ns3::NetDeviceContainer link,
    std::vector<LinkInfo>* links,
    std::shared_ptr<std::vector<std::vector<int>>> graph,
    uint32_t nodeA,
    uint32_t nodeB
);

void ChangeLinkDelay(ns3::NetDeviceContainer link, ns3::Time newDelay);


void ApplyLinkPacketLoss(
    ns3::NetDeviceContainer link,
    double errorRate
);

#endif
