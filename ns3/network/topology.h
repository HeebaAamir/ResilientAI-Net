#ifndef TOPOLOGY_H
#define TOPOLOGY_H

#include "network-types.h"
#include "ns3/network-module.h"

#include <vector>

std::vector<LinkSpec> CreateDefaultTopology();

void InstallTopology(
    uint32_t numNodes,
    const std::vector<LinkSpec>& topology,
    ns3::NodeContainer& nodes,
    std::vector<LinkInfo>& links
);

#endif

