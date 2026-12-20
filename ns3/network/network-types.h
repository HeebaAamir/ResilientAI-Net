
#ifndef NETWORK_TYPES_H
#define NETWORK_TYPES_H

#include "ns3/network-module.h"
#include "ns3/internet-module.h"

#include <cstdint>

// Shared configuration used to identify the main application flow.
struct MainFlowConfig
{
    uint32_t sourceNode = 0;
    uint32_t destinationNode = 0;
    ns3::Ipv4Address serverAddress;
    bool serverAddressSet = false;
};

// Describes a network link before it is installed
struct LinkSpec
{
    uint32_t nodeA;
    uint32_t nodeB;
    int weight;
};

// Stores information associated with an installed link
struct LinkInfo
{
    uint32_t nodeA;
    uint32_t nodeB;

    ns3::NetDeviceContainer devices;
    ns3::Ipv4InterfaceContainer interfaces;

    int weight;
    uint32_t linkId;
    bool linkUp;
};

// Stores metrics collected for each physical link
struct LinkMetrics
{
    uint64_t txPackets = 0;
    uint64_t mainFlowTxPackets = 0;
    uint64_t droppedPackets = 0;
    uint64_t queueDroppedPackets = 0;
    double delaySumMs = 0;
    uint64_t delaySamples = 0;
};

#endif
