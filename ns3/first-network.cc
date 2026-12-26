#include "failures/failure-manager.h"
#include "ns3/core-module.h"
#include "routing/dijkstra.h"
#include "network/topology.h"
#include "metrics/metrics.h"
#include "network/network-types.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/applications-module.h"
#include "ns3/ipv4-global-routing-helper.h"
#include "ns3/flow-monitor-module.h"
#include "ns3/ipv4-static-routing-helper.h"
#include "routing/ai-routing-protocol.h"
#include "controller/controller-client.h"
#include <fstream>
#include <vector>
#include <memory>
#include <climits>
#include <algorithm>
#include <map>
#include <sstream>

using namespace std;
using namespace ns3;
NS_LOG_COMPONENT_DEFINE("FirstNetwork");
int main(int argc, char *argv[])
{
    //setting a default value for time after which failure will occur
    double failureTime = 5.0;
    double degradationInterval = 1.0;

    // Endpoints of the link that will fail
    uint32_t failureNodeA = 6;
    uint32_t failureNodeB = 10;

    // Endpoints and time for the second link failure
    double secondFailureTime = 7.0;
    uint32_t secondFailureNodeA = 6;
    uint32_t secondFailureNodeB = 11;

    uint32_t degradationSteps = 3;
    uint32_t initialDelayMs = 5;
    uint32_t delayIncrementMs = 5;
    double maximumPacketErrorRate = 0.10;
    // How long the simulation continues after the link fails
    double postFailureDuration = 5.0;
    bool recoveryEnabled = false;
    double firstRestoreTime = 9.0;
    double secondRestoreTime = 10.0;

    // Configure the traffic endpoints
    uint32_t sourceNode = 0;
    uint32_t destinationNode = 14;

    // Time between consecutive UDP packets
    double trafficInterval = 0.1;

    // Configurable traffic volumes for normal runs and short tests.
    uint32_t mainPackets = 10000;
    uint32_t probePackets = 10000;

    // Configure the random seed and independent simulation run.
    uint32_t seed = 1;
    uint64_t runNumber = 1;

    // Select AI-assisted routing or standalone Dijkstra.
    string routingMode = "ai";

    // introducing cmd arguments to change time to showcase real time dynamic failures
    CommandLine cmd;
    // Allow each simulation to use a reproducible seed and run number.
    cmd.AddValue("seed", "Random number generator seed", seed);
    cmd.AddValue("runNumber", "Independent random number generator run", runNumber);
    cmd.AddValue("routingMode",
                 "Routing mode: ai or dijkstra",
                 routingMode);
    cmd.AddValue("failureTime", "Time at which the link fails", failureTime);
    cmd.AddValue("degradationInterval", "Interval between degradation events",degradationInterval);
    cmd.AddValue("failureNodeA", "First endpoint of the failing link", failureNodeA);
    cmd.AddValue("failureNodeB", "Second endpoint of the failing link", failureNodeB);
    cmd.AddValue("degradationSteps", "Number of degradation events", degradationSteps);
    cmd.AddValue("initialDelayMs", "Initial degraded link delay", initialDelayMs);
    cmd.AddValue("delayIncrementMs", "Delay increase at each step", delayIncrementMs);
    cmd.AddValue("maximumPacketErrorRate",
                 "Maximum packet error probability before link failure",
                 maximumPacketErrorRate);
    // Allow the traffic endpoints to be selected from the command line
    cmd.AddValue("sourceNode", "Source node for network traffic", sourceNode);
    cmd.AddValue("destinationNode", "Destination node for network traffic", destinationNode);
    cmd.AddValue("trafficInterval", "Time between consecutive UDP packets", trafficInterval);
    cmd.AddValue("mainPackets", "Number of main-flow UDP packets", mainPackets);
    cmd.AddValue("probePackets", "Number of packets per direct-link probe", probePackets);
    cmd.AddValue("secondFailureTime", "Time at which the second link fails", secondFailureTime);
    cmd.AddValue("secondFailureNodeA", "First endpoint of the second failing link", secondFailureNodeA);
    cmd.AddValue("secondFailureNodeB", "Second endpoint of the second failing link", secondFailureNodeB);
    cmd.AddValue("recoveryEnabled", "Enable link restoration experiment", recoveryEnabled);
    cmd.AddValue("firstRestoreTime", "Restoration time for first link", firstRestoreTime);
    cmd.AddValue("secondRestoreTime", "Restoration time for second link", secondRestoreTime);
    cmd.Parse(argc, argv);

    if (routingMode != "ai" && routingMode != "dijkstra")
    {
        cerr << "ERROR: routingMode must be 'ai' or 'dijkstra'!" << endl;
        return 1;
    }

    bool useAiRouting = (routingMode == "ai");
    cout << "Routing mode: " << routingMode << endl;

    // Apply the selected seed and independent run number before simulation.
    RngSeedManager::SetSeed(seed);
    RngSeedManager::SetRun(runNumber);
    cout << "Random seed: " << seed << " | Random run: " << runNumber << endl;
    
    double simulationEndTime = secondFailureTime + postFailureDuration;

    // Validating simulation parameters before starting
    if (failureTime <= 0 ||
    degradationInterval <= 0 ||
    degradationSteps == 0 ||
    postFailureDuration <= 0 ||
    initialDelayMs == 0 ||
    delayIncrementMs == 0 ||
    maximumPacketErrorRate < 0.0 ||
    maximumPacketErrorRate > 1.0) {

    cerr << "ERROR: Invalid simulation parameters!" << endl;
    return 1;
    }

    // Ensure both degradation schedules begin when metric collection is active.
    constexpr double metricsStartTime = 2.0;

    if (failureTime - degradationSteps * degradationInterval < metricsStartTime) {
        cerr << "ERROR: First degradation schedule begins before metric collection!"
             << endl;
        return 1;
    }

    if (secondFailureTime - degradationSteps * degradationInterval < metricsStartTime) {
        cerr << "ERROR: Second degradation schedule begins before metric collection!"
             << endl;
        return 1;
    }

    // Ensure the second failure occurs after the first
    if (secondFailureTime <= failureTime){
    cerr << "ERROR: Second failure must occur after the first!"
         << endl;
    return 1;
    }


    bool fileExists = ifstream("network_dataset.csv").good();
    ofstream dataset("network_dataset.csv", ios::app);
    if(!fileExists){
        dataset << "simulationEndTime,failureTime,flowId,txPackets,rxPackets,lostPackets,"
               "pdr,avgDelayMs,throughputMbps\n";
    }

    LogComponentEnable("UdpEchoServerApplication", LOG_LEVEL_INFO);
    LogComponentEnable("UdpEchoClientApplication", LOG_LEVEL_INFO);
    
    // Configure the number of nodes and traffic endpoints
    uint32_t numNodes = 15;

    // Validate the selected traffic endpoints
    if (sourceNode >= numNodes ||
    destinationNode >= numNodes ||
    sourceNode == destinationNode){
    cerr << "ERROR: Invalid source or destination node!" << endl;
    return 1;
    }

    // Validate the selected failure link endpoints
    if (failureNodeA >= numNodes || failureNodeB >= numNodes || failureNodeA == failureNodeB){
    cerr << "ERROR: Invalid failure link endpoints!" << endl;
    return 1;
    }

    // Validate the second failure link endpoints
    if (secondFailureNodeA >= numNodes || secondFailureNodeB >= numNodes || secondFailureNodeA == secondFailureNodeB){
    cerr << "ERROR: Invalid second failure link endpoints!" << endl;
    return 1;
    }

    // Prevent the same link from failing twice
    if ((failureNodeA == secondFailureNodeA &&
     failureNodeB == secondFailureNodeB) ||
    (failureNodeA == secondFailureNodeB &&
     failureNodeB == secondFailureNodeA)){
    cerr << "ERROR: Both failures cannot target the same link!" << endl;
    return 1;
    }

    vector<LinkSpec> topology = CreateDefaultTopology();

    NodeContainer nodes;

    auto sharedLinks = make_shared<vector<LinkInfo>>();
    vector<LinkInfo>& links = *sharedLinks;

    auto graph = make_shared<vector<vector<int>>>(
        numNodes, vector<int>(numNodes, 0)
    );

    for (const auto& spec : topology)
    {
        AddEdge(*graph, spec.nodeA, spec.nodeB, spec.weight);
    }

    auto controller = make_shared<ControllerClient>();
    bool controllerConnected = false;

    if (useAiRouting)
    {
        controllerConnected = controller->Connect();

        if (controllerConnected)
        {
            cout << "Python AI controller connected successfully!" << endl;
        }
        else
        {
            cout << "Python AI controller unavailable. "
                 << "Dijkstra fallback will be used." << endl;
        }
    }
    else
    {
        cout << "Standalone Dijkstra mode: Python controller disabled."
             << endl;
    }

    auto mainFlowConfig = make_shared<MainFlowConfig>();
    mainFlowConfig->sourceNode = sourceNode;
    mainFlowConfig->destinationNode = destinationNode;

    AiRoutingHelper routingHelper(
        sharedLinks, graph, controller, useAiRouting, mainFlowConfig
    );

    InstallTopology(
        numNodes, topology, nodes, sharedLinks, routingHelper
    );

    // Attach and verify packet monitoring callbacks.
    for (uint32_t i = 0; i < links.size(); i++)
    {
        NetDeviceContainer devices = links[i].devices;

        Ptr<PointToPointNetDevice> deviceA =
            DynamicCast<PointToPointNetDevice>(devices.Get(0));
        Ptr<PointToPointNetDevice> deviceB =
            DynamicCast<PointToPointNetDevice>(devices.Get(1));

        NS_ABORT_MSG_IF(!deviceA || !deviceB,
                        "Invalid point-to-point device on link " << i);

        bool ok = true;
        ok &= deviceA->TraceConnectWithoutContext("MacTx", MakeBoundCallback(&LinkTx, i));
        ok &= deviceB->TraceConnectWithoutContext("MacTx", MakeBoundCallback(&LinkTx, i));
        ok &= deviceA->TraceConnectWithoutContext("MacRx", MakeBoundCallback(&LinkRx, i));
        ok &= deviceB->TraceConnectWithoutContext("MacRx", MakeBoundCallback(&LinkRx, i));
        ok &= deviceA->TraceConnectWithoutContext("PhyRxDrop", MakeBoundCallback(&LinkDrop, i));
        ok &= deviceB->TraceConnectWithoutContext("PhyRxDrop", MakeBoundCallback(&LinkDrop, i));

        NS_ABORT_MSG_IF(!deviceA->GetQueue() || !deviceB->GetQueue(),
                        "Missing device queue on link " << i);

        uint32_t initialQueuePackets =
            deviceA->GetQueue()->GetNPackets() +
            deviceB->GetQueue()->GetNPackets();

        InitializeLinkQueueTracking(i, initialQueuePackets);

        ok &= deviceA->GetQueue()->TraceConnectWithoutContext(
            "Enqueue", MakeBoundCallback(&LinkQueueEnqueue, i));
        ok &= deviceB->GetQueue()->TraceConnectWithoutContext(
            "Enqueue", MakeBoundCallback(&LinkQueueEnqueue, i));
        ok &= deviceA->GetQueue()->TraceConnectWithoutContext(
            "Dequeue", MakeBoundCallback(&LinkQueueDequeue, i));
        ok &= deviceB->GetQueue()->TraceConnectWithoutContext(
            "Dequeue", MakeBoundCallback(&LinkQueueDequeue, i));

        ok &= deviceA->GetQueue()->TraceConnectWithoutContext("Drop", MakeBoundCallback(&LinkQueueDrop, i));
        ok &= deviceB->GetQueue()->TraceConnectWithoutContext("Drop", MakeBoundCallback(&LinkQueueDrop, i));

        NS_ABORT_MSG_IF(!ok, "Metric trace connection failed on link " << i);
    }

    // Find a destination IP address on a link that will remain active
    Ipv4Address serverAddress;
    bool serverAddressFound = false;

    for (const auto& link : links){
    // Check whether this link is scheduled for the first failure
    bool firstFailureLink =
        (link.nodeA == failureNodeA && link.nodeB == failureNodeB) ||
        (link.nodeA == failureNodeB && link.nodeB == failureNodeA);

    // Check whether this link is scheduled for the second failure
    bool secondFailureLink =
        (link.nodeA == secondFailureNodeA &&
         link.nodeB == secondFailureNodeB) ||
        (link.nodeA == secondFailureNodeB &&
         link.nodeB == secondFailureNodeA);

    // Skip links that are scheduled to fail
    if (firstFailureLink || secondFailureLink)
    {
        continue;
    }

    // Select an active interface belonging to the destination
    if (link.nodeA == destinationNode)
    {
        serverAddress = link.interfaces.GetAddress(0);
        serverAddressFound = true;
        break;
    }

    if (link.nodeB == destinationNode)
    {
        serverAddress = link.interfaces.GetAddress(1);
        serverAddressFound = true;
        break;
    }
}

    // Stop if no surviving destination interface was found
    if (!serverAddressFound)
    {
        cerr << "ERROR: No active destination interface found!" << endl;
        return 1;
    }

    // Share the selected server endpoint with every routing instance.
    mainFlowConfig->serverAddress = serverAddress;
    mainFlowConfig->serverAddressSet = true;

    cout << "Main-flow tracking endpoint: node "
         << sourceNode << " -> " << serverAddress << endl;

    // Find the physical link selected for failure
    NetDeviceContainer failureLink;
    bool failureLinkFound = false;

    for (const auto& link : links){
    // Check both endpoint orders because links are undirected
    if ((link.nodeA == failureNodeA &&
         link.nodeB == failureNodeB) ||
        (link.nodeA == failureNodeB &&
         link.nodeB == failureNodeA)){
        failureLink = link.devices;
        failureLinkFound = true;
        break;
        }
    }

    // Stop if the requested failure link does not exist
    if (!failureLinkFound)
    {
    cerr << "ERROR: Selected failure link does not exist in topology!"
         << endl;
    return 1;
    }

    // Find the physical link selected for the second failure  
    NetDeviceContainer secondFailureLink;
    bool secondFailureLinkFound = false;

    for (const auto& link : links){
    // Check both endpoint orders because links are undirected
    if ((link.nodeA == secondFailureNodeA &&
         link.nodeB == secondFailureNodeB) ||
        (link.nodeA == secondFailureNodeB &&
         link.nodeB == secondFailureNodeA)){
        secondFailureLink = link.devices;
        secondFailureLinkFound = true;
        break;
        }
    } 

    // Stop if the second requested failure link does not exist
    if (!secondFailureLinkFound){
    cerr << "ERROR: Second failure link does not exist in topology!"
         << endl;
    return 1;
    }

    // Configure routing metrics for every physical link
    for (const auto& link : links){
    // Get the IPv4 objects of both connected nodes
    Ptr<Ipv4> ipv4A = nodes.Get(link.nodeA)->GetObject<Ipv4>();

    Ptr<Ipv4> ipv4B = nodes.Get(link.nodeB)->GetObject<Ipv4>();

    // Find the interface belonging to this link on each node
    uint32_t interfaceA = ipv4A->GetInterfaceForDevice(link.devices.Get(0));

    uint32_t interfaceB = ipv4B->GetInterfaceForDevice(link.devices.Get(1));

    // Apply the link's routing weight at both endpoints
    ipv4A->SetMetric(interfaceA, link.weight);
    ipv4B->SetMetric(interfaceB, link.weight);
    }


    // 7. Install UDP Echo Server on Node 3
    UdpEchoServerHelper server(9);
    ApplicationContainer serverApp = server.Install(nodes.Get(destinationNode));

    serverApp.Start(Seconds(1.0));
    serverApp.Stop(Seconds(simulationEndTime));

    // 8. Install UDP Echo Client on Node 0
    UdpEchoClientHelper client(serverAddress, 9);

    // Generate more frequent traffic for meaningful network measurements
    client.SetAttribute("MaxPackets", UintegerValue(mainPackets));
    client.SetAttribute("Interval", TimeValue(Seconds(trafficInterval)));
    client.SetAttribute("PacketSize", UintegerValue(1024));

    ApplicationContainer clientApp = client.Install(nodes.Get(sourceNode));

    clientApp.Start(Seconds(2.0));
    clientApp.Stop(Seconds(simulationEndTime));

    // Install direct-link probes only when probePackets is positive.
    // Zero disables probes; it must not be passed to ns-3 MaxPackets,
    // because ns-3 interprets MaxPackets=0 as unlimited transmissions.
    if (probePackets > 0)
    {
        for (uint32_t i = 0; i < links.size(); ++i)
        {
            uint16_t probePort = 10000 + i;

            UdpEchoServerHelper probeServer(probePort);
            ApplicationContainer probeServerApp =
                probeServer.Install(nodes.Get(links[i].nodeB));

            probeServerApp.Start(Seconds(1.5));
            probeServerApp.Stop(Seconds(simulationEndTime));

            Ipv4Address probeAddress =
                links[i].interfaces.GetAddress(1);

            UdpEchoClientHelper probeClient(probeAddress, probePort);
            probeClient.SetAttribute("MaxPackets", UintegerValue(probePackets));
            probeClient.SetAttribute("Interval", TimeValue(Seconds(0.2)));
            probeClient.SetAttribute("PacketSize", UintegerValue(256));

            ApplicationContainer probeClientApp =
                probeClient.Install(nodes.Get(links[i].nodeA));

            probeClientApp.Start(Seconds(2.1));
            probeClientApp.Stop(Seconds(simulationEndTime));
        }

        cout << "Installed " << probePackets
             << " direct-link probe packets per physical link across "
             << links.size() << " links." << endl;
    }
    else
    {
        cout << "Direct-link probes disabled (probePackets=0)." << endl;
    }

    // 9. Run simulation
    FlowMonitorHelper flowmon;
    Ptr<FlowMonitor> monitor = flowmon.InstallAll();

    Ptr<Ipv4FlowClassifier> classifier = DynamicCast<Ipv4FlowClassifier>(flowmon.GetClassifier());

    // Assign a unique ID to this simulation execution
    uint32_t runId =
    GetNextRunId("data/resilientai_15node_queue_dataset_bidirectional.csv");
    cout << "Dataset run ID: " << runId << endl;

    // Gradually degrade the first selected link before its failure.
    for (uint32_t i = 0; i < degradationSteps; i++)
    {
        double eventTime = failureTime -
            (degradationSteps - i) * degradationInterval;

        uint32_t delayMs = initialDelayMs + i * delayIncrementMs;

        double errorRate = maximumPacketErrorRate *
            static_cast<double>(i + 1) / degradationSteps;

        Simulator::Schedule(
            Seconds(eventTime),
            &ChangeLinkDelay,
            failureLink,
            MilliSeconds(delayMs)
        );

        Simulator::Schedule(
            Seconds(eventTime),
            &ApplyLinkPacketLoss,
            failureLink,
            errorRate
        );
    }

    // Apply the same gradual degradation independently to the second link.
    for (uint32_t i = 0; i < degradationSteps; i++)
    {
        double eventTime = secondFailureTime -
            (degradationSteps - i) * degradationInterval;

        uint32_t delayMs = initialDelayMs + i * delayIncrementMs;

        double errorRate = maximumPacketErrorRate *
            static_cast<double>(i + 1) / degradationSteps;

        Simulator::Schedule(
            Seconds(eventTime),
            &ChangeLinkDelay,
            secondFailureLink,
            MilliSeconds(delayMs)
        );

        Simulator::Schedule(
            Seconds(eventTime),
            &ApplyLinkPacketLoss,
            secondFailureLink,
            errorRate
        );
    }
// Schedule the actual link failure
Simulator::Schedule(Seconds(failureTime),&FailLink, nodes, failureLink, &links, graph,failureNodeA,failureNodeB,sourceNode,destinationNode,serverAddress);

// Schedule the 2nd link failure
Simulator::Schedule(Seconds(secondFailureTime), &FailLink, nodes, secondFailureLink, &links, graph, secondFailureNodeA, secondFailureNodeB, sourceNode, destinationNode, serverAddress);

if (recoveryEnabled)
{
    if (firstRestoreTime <= failureTime ||
        secondRestoreTime <= secondFailureTime ||
        firstRestoreTime >= simulationEndTime ||
        secondRestoreTime >= simulationEndTime)
    {
        cerr << "ERROR: Invalid link restoration times!" << endl;
        return 1;
    }

    Simulator::Schedule(Seconds(firstRestoreTime), &RestoreLink,
        nodes, failureLink, &links, graph, failureNodeA, failureNodeB);

    Simulator::Schedule(Seconds(secondRestoreTime), &RestoreLink,
        nodes, secondFailureLink, &links, graph,
        secondFailureNodeA, secondFailureNodeB);
}

// Start collecting metrics at 2 seconds
    Simulator::Schedule(
    Seconds(2.0),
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

// Start recording per-link metrics at 2 seconds.
// Collect one row per physical link at each sampling interval.
Simulator::Schedule(
    Seconds(2.0),
    &CollectLinkMetrics,
    &links,
    runId,
    simulationEndTime,
    failureTime,
    failureNodeA,
    failureNodeB,
    secondFailureTime,
    secondFailureNodeA,
    secondFailureNodeB
);

    Simulator::Stop(Seconds(simulationEndTime + 1.0));

    cout << "Starting 15-node network simulation..." << endl;

    Simulator::Run();
    monitor->CheckForLostPackets();
    auto flowStats = monitor->GetFlowStats();

    for (const auto &flow : flowStats)
{
    auto stats = flow.second;

    auto tuple = classifier->FindFlow(flow.first);
    if (tuple.destinationPort != 9 && tuple.sourcePort != 9)
    {
        continue;
    }

    cout << "Flow " << flow.first << ": "
     << tuple.sourceAddress << " -> "
     << tuple.destinationAddress
     << " | Source port: " << tuple.sourcePort
     << " | Destination port: " << tuple.destinationPort
     << endl;

    double pdr = 0.0;
    double avgDelayMs = 0.0;
    double throughputMbps = 0.0;

    if (stats.txPackets > 0)
    {
        pdr = (double)stats.rxPackets / stats.txPackets * 100.0;
    }

    if (stats.rxPackets > 0)
    {
        avgDelayMs =
            stats.delaySum.GetSeconds() / stats.rxPackets * 1000.0;

        double duration =
            (stats.timeLastRxPacket - stats.timeFirstTxPacket).GetSeconds();

        if (duration > 0)
        {
            throughputMbps =
                (stats.rxBytes * 8.0) / duration / 1000000.0;
        }
    }

    cout << "[FLOW STATS] "
         << "Flow=" << flow.first
         << " TX=" << stats.txPackets
         << " RX=" << stats.rxPackets
         << " Lost=" << stats.lostPackets
         << " PDR=" << pdr << "%"
         << " AvgDelay=" << avgDelayMs << " ms"
         << " Throughput=" << throughputMbps << " Mbps"
         << endl;

    if (tuple.destinationPort == 9)
    {
        dataset << Simulator::Now().GetSeconds() << ","
                << failureTime << ","
                << flow.first << ","
                << stats.txPackets << ","
                << stats.rxPackets << ","
                << stats.lostPackets << ","
                << pdr << ","
                << avgDelayMs << ","
                << throughputMbps << "\n";
    }
}

    
dataset.close();
    monitor->SerializeToXmlFile(
    "first-network-flowmon.xml",
    true,
    true
);
    Simulator::Destroy();
    if (controller)
        controller->Disconnect();

    cout << "Simulation completed successfully!"
              << endl;

    return 0;
}
