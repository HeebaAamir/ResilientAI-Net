#ifndef AI_ROUTING_H
#define AI_ROUTING_H

#include "../network/network-types.h"
#include "../controller/controller-client.h"

#include "ns3/network-module.h"
#include "ns3/internet-module.h"

#include <memory>
#include <vector>

bool InstallAiRoutes(
    ns3::NodeContainer nodes,
    std::vector<LinkInfo>* links,
    std::shared_ptr<std::vector<std::vector<int>>> graph,
    uint32_t sourceNode,
    uint32_t destinationNode,
    ns3::Ipv4Address destination,
    ControllerClient& controller
);

#endif
