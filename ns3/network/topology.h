#ifndef TOPOLOGY_H
#define TOPOLOGY_H

#include "network-types.h"
#include "ns3/network-module.h"

#include <vector>
#include <memory>
#include "ns3/ipv4-routing-helper.h"

std::vector<LinkSpec> CreateDefaultTopology();

void InstallTopology(
    uint32_t numNodes,
    const std::vector<LinkSpec>& topology,
    ns3::NodeContainer& nodes,
    std::shared_ptr<std::vector<LinkInfo>> links,
    const ns3::Ipv4RoutingHelper& routingHelper
);

#endif

