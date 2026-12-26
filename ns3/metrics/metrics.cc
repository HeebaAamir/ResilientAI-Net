
#include "metrics.h"
#include "../routing/routing-decision-tag.h"
#include "ns3/point-to-point-module.h"
#include <fstream>
#include <sstream>
#include <algorithm>
#include "ns3/ipv4-header.h"
#include "ns3/udp-header.h"
#include "ns3/ppp-header.h"

using namespace std;
using namespace ns3;

// Shared per-link metrics
map<uint32_t, LinkMetrics> linkMetrics;
// Most recently completed interval, retained for live routing decisions.
map<uint32_t, LinkMetrics> completedLinkMetrics;
map<pair<uint32_t, uint64_t>, Time> linkTxTimes;

struct QueueOccupancyState
{
    uint32_t currentPackets = 0;
    uint32_t peakPackets = 0;
    double occupancyTimeArea = 0.0;
    Time lastUpdate;
    Time intervalStart;
};

static map<uint32_t, QueueOccupancyState> queueOccupancy;

static void UpdateQueueOccupancy(uint32_t id, Time now)
{
    auto it = queueOccupancy.find(id);
    NS_ABORT_MSG_IF(it == queueOccupancy.end(),
                    "Queue tracking not initialized for link " << id);

    QueueOccupancyState& state = it->second;
    Time elapsed = now - state.lastUpdate;

    NS_ABORT_MSG_IF(elapsed < Seconds(0),
                    "Queue tracking time moved backwards for link " << id);

    state.occupancyTimeArea +=
        state.currentPackets * elapsed.GetSeconds();
    state.lastUpdate = now;
}

void InitializeLinkQueueTracking(uint32_t id, uint32_t initialPackets)
{
    QueueOccupancyState state;
    state.currentPackets = initialPackets;
    state.peakPackets = initialPackets;
    state.lastUpdate = Simulator::Now();
    state.intervalStart = Simulator::Now();
    queueOccupancy[id] = state;
}

void LinkQueueEnqueue(uint32_t id, Ptr<const Packet> packet)
{
    (void)packet;
    UpdateQueueOccupancy(id, Simulator::Now());

    QueueOccupancyState& state = queueOccupancy.at(id);
    ++state.currentPackets;
    state.peakPackets = max(state.peakPackets, state.currentPackets);
}

void LinkQueueDequeue(uint32_t id, Ptr<const Packet> packet)
{
    (void)packet;
    UpdateQueueOccupancy(id, Simulator::Now());

    QueueOccupancyState& state = queueOccupancy.at(id);
    NS_ABORT_MSG_IF(state.currentPackets == 0,
                    "Queue occupancy underflow on link " << id);
    --state.currentPackets;
}

// Packet transmission callback
void LinkTx(uint32_t id, Ptr<const Packet> packet)
{
    linkMetrics[id].txPackets++;
    linkTxTimes[{id, packet->GetUid()}] = Simulator::Now();

    Ptr<Packet> copy = packet->Copy();

    PppHeader ppp;
    if (copy->RemoveHeader(ppp) == 0 || ppp.GetProtocol() != 0x0021)
        return;

    Ipv4Header ipv4;
    if (copy->RemoveHeader(ipv4) == 0 || ipv4.GetProtocol() != 17)
        return;

    UdpHeader udp;
    if (copy->RemoveHeader(udp) == 0)
        return;

    if (udp.GetSourcePort() == 9 || udp.GetDestinationPort() == 9)
        linkMetrics[id].mainFlowTxPackets++;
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

// Diagnostic for tagged main-flow packet drops across all links.
static void LogMainFlowDrop(
    const char* dropType,
    uint32_t id,
    Ptr<const Packet> packet
)
{
    Ptr<Packet> copy = packet->Copy();

    // Point-to-point device traces may expose the PPP header.
    PppHeader ppp;
    if (copy->PeekHeader(ppp) > 0 && ppp.GetProtocol() == 0x0021)
        copy->RemoveHeader(ppp);

    Ipv4Header ipv4;
    if (copy->RemoveHeader(ipv4) == 0 || ipv4.GetProtocol() != 17)
        return;

    UdpHeader udp;
    if (copy->RemoveHeader(udp) == 0)
        return;

    uint16_t sourcePort = udp.GetSourcePort();
    uint16_t destinationPort = udp.GetDestinationPort();

    // Include requests and replies belonging to UDP port 9.
    if (sourcePort != 9 && destinationPort != 9)
        return;

    RoutingDecisionTag tag;
    bool hasTag = packet->PeekPacketTag(tag);

    // Only report packets tracked by the routing-decision system.
    if (!hasTag)
        return;

    cout << "[DROP DIAGNOSTIC]"
         << " type=" << dropType
         << " time=" << Simulator::Now().GetSeconds()
         << " link=" << id
         << " uid=" << packet->GetUid()
         << " direction="
         << (destinationPort == 9 ? "REQUEST" : "REPLY")
         << " src=" << ipv4.GetSource()
         << ":" << sourcePort
         << " dst=" << ipv4.GetDestination()
         << ":" << destinationPort
         << " decision=" << tag.GetDecisionId()
         << " previous=" << tag.GetPreviousNode()
         << " next=" << tag.GetSelectedNextHop()
         << " destination_node=" << tag.GetDestinationNode()
         << endl;
}

// Link packet-drop callback
void LinkDrop(uint32_t id, Ptr<const Packet> packet)
{
    LogMainFlowDrop("PHY", id, packet);

    linkMetrics[id].droppedPackets++;
    linkTxTimes.erase({id, packet->GetUid()});
}

// Queue packet-drop callback
void LinkQueueDrop(uint32_t id, Ptr<const Packet> packet)
{
    LogMainFlowDrop("QUEUE", id, packet);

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

    const string filename = "data/resilientai_15node_queue_dataset_bidirectional.csv";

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
             << "delay_ms,loss_rate,queue_occ,queue_occ_avg,queue_occ_peak,"
             << "link_up,future_failure,main_flow_tx_packets_bidirectional\n";
    }

    uint32_t mismatchLinks = 0;
    uint32_t invalidQueueLinks = 0;
    uint32_t maxQueueMismatch = 0;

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

        // Integrate occupancy up to this collection timestamp.
        UpdateQueueOccupancy(link.linkId, Simulator::Now());
        QueueOccupancyState& queueState = queueOccupancy.at(link.linkId);

        double intervalSeconds =
            (Simulator::Now() - queueState.intervalStart).GetSeconds();

        double queueOccAvg = intervalSeconds > 0.0
            ? queueState.occupancyTimeArea / intervalSeconds
            : static_cast<double>(queueState.currentPackets);

        uint32_t queueOccPeak = queueState.peakPackets;

        // Preserve the instantaneous occupancy for comparison.
        uint32_t queueOcc = 0;
        bool queuesValid = true;

        for (uint32_t side = 0; side < 2; side++)
        {
            Ptr<PointToPointNetDevice> device =
                DynamicCast<PointToPointNetDevice>(
                    link.devices.Get(side));

            if (device && device->GetQueue())
            {
                queueOcc += device->GetQueue()->GetNPackets();
            }
            else
            {
                queuesValid = false;
            }
        }

        if (!queuesValid)
        {
            ++invalidQueueLinks;
        }
        else
        {
            uint32_t mismatch =
                queueState.currentPackets > queueOcc
                    ? queueState.currentPackets - queueOcc
                    : queueOcc - queueState.currentPackets;

            if (mismatch > 0)
            {
                ++mismatchLinks;
                maxQueueMismatch = max(maxQueueMismatch, mismatch);

                cerr << "[QUEUE-MISMATCH] time=" << now
                     << " link=" << link.linkId
                     << " tracked=" << queueState.currentPackets
                     << " actual=" << queueOcc
                     << " difference=" << mismatch << endl;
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
             << queueOccAvg << ","
             << queueOccPeak << ","
             << (link.linkUp ? 1 : 0) << ","
             << futureFailure << ","
             << metrics.mainFlowTxPackets << "\n";

        // Publish this completed interval before resetting its accumulators.
        completedLinkMetrics[link.linkId] = metrics;

        // Reset interval accumulators, preserving the live packet count.
        metrics = LinkMetrics{};
        queueState.occupancyTimeArea = 0.0;
        queueState.peakPackets = queueState.currentPackets;
        queueState.intervalStart = Simulator::Now();
    }

    cout << "[QUEUE-CHECK] time=" << now
         << " links=" << links->size()
         << " mismatches=" << mismatchLinks
         << " invalid_queues=" << invalidQueueLinks
         << " max_difference=" << maxQueueMismatch << endl;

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
