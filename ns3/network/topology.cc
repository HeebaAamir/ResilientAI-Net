#include "topology.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"

std::vector<LinkSpec> CreateDefaultTopology()
{
    return {
        {0, 1, 1},
        {1, 5, 1},

        {0, 2, 4},
        {2, 3, 4},
        {3, 5, 4},

        {0, 4, 7},
        {4, 5, 7}
    };
}

void InstallTopology(
    uint32_t numNodes,
    const std::vector<LinkSpec>& topology,
    ns3::NodeContainer& nodes,
    std::vector<LinkInfo>& links
)
{
    nodes.Create(numNodes);

    ns3::PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", ns3::StringValue("5Mbps"));
    p2p.SetChannelAttribute("Delay", ns3::StringValue("2ms"));

    ns3::InternetStackHelper internet;
    internet.Install(nodes);

    for (uint32_t i = 0; i < topology.size(); i++)
    {
        const auto& spec = topology[i];

        ns3::NetDeviceContainer devices =
            p2p.Install(nodes.Get(spec.nodeA), nodes.Get(spec.nodeB));

        ns3::Ipv4AddressHelper address;
        uint32_t subnetNumber = i + 1;

        address.SetBase(
            ns3::Ipv4Address(0x0A010000 + (subnetNumber << 8)),
            ns3::Ipv4Mask("255.255.255.0")
        );

        ns3::Ipv4InterfaceContainer interfaces =
            address.Assign(devices);

        links.push_back({
            spec.nodeA,
            spec.nodeB,
            devices,
            interfaces,
            spec.weight,
            i,
            true
        });
    }
}
