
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
    linkTxTimes.erase({id, packet->GetUid()});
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

// Collect per-link measurements and link-specific future-failure labels
void CollectLinkMetrics(
    vector<LinkInfo>* links,
    uint32_t runId,
    double simulationEndTime,
    double failureTime,
    uint32_t failureNodeA,
    uint32_t failureNodeB,
    double secondFailureTime,
    uint32_t secondFailureNodeA,
    uint32_t secondFailureNodeB)
{
    double now = Simulator::Now().GetSeconds();

    const string filename = "resilientai_15node_dataset.csv";

    bool exists = ifstream(filename).good();
    ofstream file(filename, ios::app);

    if (!file.is_open())
    {
        cerr << "ERROR: Could not open " << filename << endl;
        return;
    }

    if (!exists)
    {
        file << "run_id,time,link_id,node_a,node_b,weight,"
             << "delay_ms,loss_rate,queue_occ,link_up,future_failure\n";
    }

    for (auto& link : *links)
    {
        LinkMetrics& metrics = linkMetrics[link.linkId];

        // Calculate average delay for this sampling interval
        double delayMs = metrics.delaySamples > 0
            ? metrics.delaySumMs / metrics.delaySamples
            : -1.0;

        // Estimate packet loss using observed transmission and drop counts
        uint64_t totalDrops =
            metrics.droppedPackets + metrics.queueDroppedPackets;

        double lossRate = metrics.txPackets > 0
            ? min(1.0,
                  static_cast<double>(totalDrops) / metrics.txPackets)
            : -1.0;

        // Measure the combined queue occupancy at both ends
        uint32_t queueOcc = 0;

        for (uint32_t side = 0; side < 2; side++)
        {
            Ptr<PointToPointNetDevice> device =
                DynamicCast<PointToPointNetDevice>(
                    link.devices.Get(side));

            if (device && device->GetQueue())
            {
                queueOcc += device->GetQueue()->GetNPackets();
            }
        }

        // Check whether this exact physical link is scheduled to fail
        bool firstFailureLink =
            (link.nodeA == failureNodeA &&
             link.nodeB == failureNodeB) ||
            (link.nodeA == failureNodeB &&
             link.nodeB == failureNodeA);

        bool secondFailureLink =
            (link.nodeA == secondFailureNodeA &&
             link.nodeB == secondFailureNodeB) ||
            (link.nodeA == secondFailureNodeB &&
             link.nodeB == secondFailureNodeA);

        // Positive label only when this particular link will fail
        // within the next two seconds
        bool firstFailureUpcoming =
            firstFailureLink &&
            failureTime > now &&
            failureTime <= now + 2.0;

        bool secondFailureUpcoming =
            secondFailureLink &&
            secondFailureTime > now &&
            secondFailureTime <= now + 2.0;

        int futureFailure =
            (firstFailureUpcoming || secondFailureUpcoming) ? 1 : 0;

        file << runId << ","
             << now << ","
             << link.linkId << ","
             << link.nodeA << ","
             << link.nodeB << ","
             << link.weight << ","
             << delayMs << ","
             << lossRate << ","
             << queueOcc << ","
             << (link.linkUp ? 1 : 0) << ","
             << futureFailure << "\n";

        // Reset interval measurements after writing this sample
        metrics = LinkMetrics{};
    }

    file.close();

    if (now + 1.0 <= simulationEndTime)
    {
        Simulator::Schedule(
            Seconds(1.0),
            &CollectLinkMetrics,
            links,
            runId,
            simulationEndTime,
            failureTime,
            failureNodeA,
            failureNodeB,
            secondFailureTime,
            secondFailureNodeA,
            secondFailureNodeB);
    }
}

// Return the next run ID. A new dataset starts at run ID 0.
uint32_t GetNextRunId(const string& filename)
{
    ifstream input(filename);
    string line;

    if (!input.is_open())
    {
        return 0;
    }

    // Skip CSV header
    getline(input, line);

    uint32_t maxRunId = 0;
    bool foundRun = false;

    while (getline(input, line))
    {
        string firstColumn;
        stringstream row(line);

        if (getline(row, firstColumn, ',') &&
            !firstColumn.empty())
        {
            try
            {
                uint32_t currentRunId = stoul(firstColumn);

                if (!foundRun || currentRunId > maxRunId)
                {
                    maxRunId = currentRunId;
                }

                foundRun = true;
            }
            catch (const exception&)
            {
                continue;
            }
        }
    }

    return foundRun ? maxRunId + 1 : 0;
}
