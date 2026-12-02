
#include "metrics.h"
#include "ns3/point-to-point-module.h"
#include <fstream>
#include <sstream>
#include <algorithm>

using namespace std;
using namespace ns3;

// Shared per-link metrics
map<uint32_t, LinkMetrics> linkMetrics;
map<pair<uint32_t, uint64_t>, Time> linkTxTimes;

// Packet transmission callback
void LinkTx(uint32_t id, Ptr<const Packet> packet)
{
    linkMetrics[id].txPackets++;
    linkTxTimes[{id, packet->GetUid()}] = Simulator::Now();
}

// Packet reception callback
void LinkRx(uint32_t id, Ptr<const Packet> packet)
{
    auto key = make_pair(id, packet->GetUid());
    auto it = linkTxTimes.find(key);

    if (it != linkTxTimes.end())
    {
        double delay =
            (Simulator::Now() - it->second).GetMilliSeconds();

        linkMetrics[id].delaySumMs += delay;
        linkMetrics[id].delaySamples++;
        linkTxTimes.erase(it);
    }
}

// Link packet-drop callback
void LinkDrop(uint32_t id, Ptr<const Packet> packet)
{
    linkMetrics[id].droppedPackets++;
    linkTxTimes.erase({id, packet->GetUid()});
}

// Queue packet-drop callback
void LinkQueueDrop(uint32_t id, Ptr<const Packet> packet)
{
    linkMetrics[id].queueDroppedPackets++;
}

// Collect flow-level metrics
void CollectMetrics(
    Ptr<FlowMonitor> monitor,
    Ptr<Ipv4FlowClassifier> classifier,
    double failureTime,
    uint32_t failureNodeA,
    uint32_t failureNodeB,
    double secondFailureTime,
    uint32_t secondFailureNodeA,
    uint32_t secondFailureNodeB,
    uint32_t runId,
    double simulationEndTime,
    double trafficInterval)
{
    auto flowStats = monitor->GetFlowStats();
    static map<FlowId, FlowMonitor::FlowStats> previousStats;

    for (const auto& flow : flowStats)
    {
        auto stats = flow.second;
        auto tuple = classifier->FindFlow(flow.first);

        if (tuple.destinationPort != 9)
            continue;

        auto previous = previousStats[flow.first];

        uint64_t txPackets = stats.txPackets - previous.txPackets;
        uint64_t rxPackets = stats.rxPackets - previous.rxPackets;
        uint64_t rxBytes = stats.rxBytes - previous.rxBytes;

        if (txPackets == 0)
        {
            previousStats[flow.first] = stats;
            continue;
        }

        Time delay = stats.delaySum - previous.delaySum;

        double pdr = static_cast<double>(rxPackets) / txPackets * 100.0;

        double avgDelayMs = rxPackets > 0
            ? delay.GetSeconds() / rxPackets * 1000.0
            : 0.0;

        double throughputMbps = rxBytes * 8.0 / 1000000.0;
        double sampleTime = Simulator::Now().GetSeconds();

        bool firstFailureUpcoming =
            failureTime > sampleTime &&
            failureTime <= sampleTime + 2.0;

        bool secondFailureUpcoming =
            secondFailureTime > sampleTime &&
            secondFailureTime <= sampleTime + 2.0;

        int futureFailure =
            (firstFailureUpcoming || secondFailureUpcoming) ? 1 : 0;

        bool fileExists =
            ifstream("multi_failure_dataset_v3.csv").good();

        ofstream dataset("multi_failure_dataset_v3.csv", ios::app);

        if (!fileExists)
        {
            dataset << "runId,sampleTime,flowId,txPackets,rxPackets,rxBytes,"
                    << "pdr,avgDelayMs,throughputMbps,futureFailure,"
                    << "failureTime,failureNodeA,failureNodeB,"
                    << "secondFailureTime,secondFailureNodeA,secondFailureNodeB,"
                    << "trafficInterval\n";
        }

        dataset << runId << ","
                << sampleTime << ","
                << flow.first << ","
                << txPackets << ","
                << rxPackets << ","
                << rxBytes << ","
                << pdr << ","
                << avgDelayMs << ","
                << throughputMbps << ","
                << futureFailure << ","
                << failureTime << ","
                << failureNodeA << ","
                << failureNodeB << ","
                << secondFailureTime << ","
                << secondFailureNodeA << ","
                << secondFailureNodeB << ","
                << trafficInterval << "\n";

        previousStats[flow.first] = stats;
    }

    if (Simulator::Now().GetSeconds() < simulationEndTime)
    {
        Simulator::Schedule(
            Seconds(1.0),
            &CollectMetrics,
            monitor,
            classifier,
            failureTime,
            failureNodeA,
            failureNodeB,
            secondFailureTime,
            secondFailureNodeA,
            secondFailureNodeB,
            runId,
            simulationEndTime,
            trafficInterval
        );
    }
}

// Collect per-link metrics
void CollectLinkMetrics(
    vector<LinkInfo>* links,
    uint32_t runId,
    double simulationEndTime)
{
    double now = Simulator::Now().GetSeconds();

    bool exists = ifstream("per_link_metrics.csv").good();
    ofstream file("per_link_metrics.csv", ios::app);

    if (!exists)
    {
        file << "run_id,time,link_id,delay_ms,loss_rate,"
             << "queue_occ,link_up\n";
    }

    for (auto& link : *links)
    {
        uint64_t tx = linkMetrics[link.linkId].txPackets;
        uint64_t queueDrops =
            linkMetrics[link.linkId].queueDroppedPackets;

        uint64_t samples = linkMetrics[link.linkId].delaySamples;

        double delayMs = samples > 0
            ? linkMetrics[link.linkId].delaySumMs / samples
            : -1.0;

        double lossRate = (tx + queueDrops) > 0
            ? static_cast<double>(queueDrops) / (tx + queueDrops)
            : -1.0;

        uint32_t queueOcc = 0;

        for (uint32_t side = 0; side < 2; side++)
        {
            Ptr<PointToPointNetDevice> device =
                DynamicCast<PointToPointNetDevice>(
                    link.devices.Get(side));

            if (device && device->GetQueue())
                queueOcc += device->GetQueue()->GetNPackets();
        }

        file << runId << ","
             << now << ","
             << link.linkId << ","
             << delayMs << ","
             << lossRate << ","
             << queueOcc << ","
             << (link.linkUp ? 1 : 0) << "\n";

        linkMetrics[link.linkId] = LinkMetrics{};
    }

    if (now + 1.0 <= simulationEndTime)
    {
        Simulator::Schedule(
            Seconds(1.0),
            &CollectLinkMetrics,
            links,
            runId,
            simulationEndTime);
    }
}

// Get the next available dataset run ID
uint32_t GetNextRunId(const string& filename)
{
    ifstream input(filename);
    string line;
    uint32_t maxRunId = 0;

    if (!input.is_open())
        return 1;

    getline(input, line);

    while (getline(input, line))
    {
        string firstColumn;
        stringstream row(line);

        if (getline(row, firstColumn, ',') && !firstColumn.empty())
        {
            uint32_t currentRunId = stoul(firstColumn);
            maxRunId = max(maxRunId, currentRunId);
        }
    }

    return maxRunId + 1;
}
