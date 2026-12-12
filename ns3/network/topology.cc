#include "topology.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"

std::vector<LinkSpec> CreateDefaultTopology()
{
    return {
        // Access layer (0-5) to Distribution layer (6-9)
        {0, 6, 1},
        {0, 7, 2},
        {1, 6, 1},
        {1, 8, 2},
        {2, 7, 1},
        {2, 8, 2},
        {3, 8, 1},
        {3, 9, 2},
        {4, 7, 1},
        {4, 9, 2},
        {5, 8, 1},
        {5, 9, 2},

        // Distribution layer (6-9) to Core layer (10-14)
        {6, 10, 1},
        {6, 11, 2},
        {7, 11, 1},
        {7, 12, 2},
        {8, 12, 1},
        {8, 13, 2},
        {9, 13, 1},
        {9, 14, 2},

        // Partially meshed core layer
        {10, 11, 1},
        {10, 12, 2},
        {10, 13, 3},
        {11, 12, 1},
        {11, 14, 2},
        {12, 13, 1},
        {12, 14, 2},
        {13, 14, 1},
        {10, 14, 3},
        {11, 13, 3}
    };
}

void InstallTopology(
    uint32_t numNodes,
    const std::vector<LinkSpec>& topology,
    ns3::NodeContainer& nodes,
    std::shared_ptr<std::vector<LinkInfo>> links,
    const ns3::Ipv4RoutingHelper& routingHelper
)
{
    nodes.Create(numNodes);

    ns3::PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", ns3::StringValue("5Mbps"));
    p2p.SetChannelAttribute("Delay", ns3::StringValue("2ms"));

    ns3::InternetStackHelper internet;
    internet.SetRoutingHelper(routingHelper);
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

        links->push_back({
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
