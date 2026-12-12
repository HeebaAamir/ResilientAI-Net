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
#include "routing/ai-routing.h"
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
void RunAiRouting(
    NodeContainer nodes,
    vector<LinkInfo>* links,
    shared_ptr<vector<vector<int>>> graph,
    uint32_t sourceNode,
    uint32_t destinationNode,
    Ipv4Address destination,
    ControllerClient* controller
)
{
    if (controller == nullptr)
        return;

    cout << "\n--- Running AI routing ---" << endl;

    bool success = InstallAiRoutes(
        nodes,
        links,
        graph,
        sourceNode,
        destinationNode,
        destination,
        *controller
    );

    if (!success)
    {
        cerr << "AI routing failed. Existing routes will be retained."
             << endl;
    }
}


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
    // How long the simulation continues after the link fails
    double postFailureDuration = 5.0;

    // Configure the traffic endpoints
    uint32_t sourceNode = 0;
    uint32_t destinationNode = 14;

    // Time between consecutive UDP packets
    double trafficInterval = 0.1;

    // Configure the random seed and independent simulation run.
    uint32_t seed = 1;
    uint64_t runNumber = 1;

    // introducing cmd arguments to change time to showcase real time dynamic failures
    CommandLine cmd;
    // Allow each simulation to use a reproducible seed and run number.
    cmd.AddValue("seed", "Random number generator seed", seed);
    cmd.AddValue("runNumber", "Independent random number generator run", runNumber);
    cmd.AddValue("failureTime", "Time at which the link fails", failureTime);
    cmd.AddValue("degradationInterval", "Interval between degradation events",degradationInterval);
    cmd.AddValue("failureNodeA", "First endpoint of the failing link", failureNodeA);
    cmd.AddValue("failureNodeB", "Second endpoint of the failing link", failureNodeB);
    cmd.AddValue("degradationSteps", "Number of degradation events", degradationSteps);
    cmd.AddValue("initialDelayMs", "Initial degraded link delay", initialDelayMs);
    cmd.AddValue("delayIncrementMs", "Delay increase at each step", delayIncrementMs);
    // Allow the traffic endpoints to be selected from the command line
    cmd.AddValue("sourceNode", "Source node for network traffic", sourceNode);
    cmd.AddValue("destinationNode", "Destination node for network traffic", destinationNode);
    cmd.AddValue("trafficInterval", "Time between consecutive UDP packets", trafficInterval);
    cmd.AddValue("secondFailureTime", "Time at which the second link fails", secondFailureTime);
    cmd.AddValue("secondFailureNodeA", "First endpoint of the second failing link", secondFailureNodeA);
    cmd.AddValue("secondFailureNodeB", "Second endpoint of the second failing link", secondFailureNodeB);
    cmd.Parse(argc, argv);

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
    delayIncrementMs == 0) {

    cerr << "ERROR: Invalid simulation parameters!" << endl;
    return 1;
    }

    // Ensureingall degradation events happen before the failure
    if (failureTime <= degradationInterval * degradationSteps) {
    cerr << "ERROR: Failure time is too early for the degradation schedule!"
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
    vector<LinkInfo> links;

     InstallTopology(numNodes, topology, nodes, links);

     // Attach packet monitoring callbacks
    for (uint32_t i = 0; i < links.size(); i++){
    NetDeviceContainer devices = links[i].devices;

    Ptr<PointToPointNetDevice> deviceA =
        DynamicCast<PointToPointNetDevice>(devices.Get(0));

    Ptr<PointToPointNetDevice> deviceB =
        DynamicCast<PointToPointNetDevice>(devices.Get(1));

    deviceA->TraceConnectWithoutContext("MacTx", MakeBoundCallback(&LinkTx, i));
    deviceB->TraceConnectWithoutContext("MacTx", MakeBoundCallback(&LinkTx, i));

    deviceA->TraceConnectWithoutContext("MacRx", MakeBoundCallback(&LinkRx, i));
    deviceB->TraceConnectWithoutContext("MacRx", MakeBoundCallback(&LinkRx, i));

    deviceA->TraceConnectWithoutContext("PhyRxDrop", MakeBoundCallback(&LinkDrop, i));
    deviceB->TraceConnectWithoutContext("PhyRxDrop", MakeBoundCallback(&LinkDrop, i));

    deviceA->GetQueue()->TraceConnectWithoutContext("Drop", MakeBoundCallback(&LinkQueueDrop, i));
    deviceB->GetQueue()->TraceConnectWithoutContext("Drop", MakeBoundCallback(&LinkQueueDrop, i));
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

    // Create an adjacency matrix using the total number of network nodes
    auto graph = make_shared<vector<vector<int>>>(
    nodes.GetN(),
    vector<int>(nodes.GetN(), 0)
    );

    // Build the graph using the registered physical links
    for (const auto& link : links){
    AddEdge(*graph, link.nodeA, link.nodeB, link.weight);
    }

    // Connect to the persistent Python AI controller
    ControllerClient controller;

    bool controllerConnected = controller.Connect();

    if (controllerConnected){
    cout << "Python AI controller connected successfully!"
         << endl;
    }else{
    cout << "Python AI controller unavailable. "
         << "Dijkstra fallback will be used." << endl;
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

    // Calculate routing tables using the configured metrics
    Ipv4GlobalRoutingHelper::PopulateRoutingTables();

    // 7. Install UDP Echo Server on Node 3
    UdpEchoServerHelper server(9);
    ApplicationContainer serverApp = server.Install(nodes.Get(destinationNode));

    serverApp.Start(Seconds(1.0));
    serverApp.Stop(Seconds(simulationEndTime));

    // 8. Install UDP Echo Client on Node 0
    UdpEchoClientHelper client(serverAddress, 9);

    // Generate more frequent traffic for meaningful network measurements
    client.SetAttribute("MaxPackets", UintegerValue(10000));
    client.SetAttribute("Interval", TimeValue(Seconds(trafficInterval)));
    client.SetAttribute("PacketSize", UintegerValue(1024));

    ApplicationContainer clientApp = client.Install(nodes.Get(sourceNode));

    clientApp.Start(Seconds(2.0));
    clientApp.Stop(Seconds(simulationEndTime));

    // Install lightweight direct-link probes on all 30 physical links.
    // Each link gets its own UDP echo server and client.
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
        probeClient.SetAttribute("MaxPackets", UintegerValue(10000));
        probeClient.SetAttribute("Interval", TimeValue(Seconds(0.2)));
        probeClient.SetAttribute("PacketSize", UintegerValue(256));

        ApplicationContainer probeClientApp =
            probeClient.Install(nodes.Get(links[i].nodeA));

        probeClientApp.Start(Seconds(2.1));
        probeClientApp.Stop(Seconds(simulationEndTime));
    }

    cout << "Installed direct-link probes on "
         << links.size() << " physical links." << endl;

    // 9. Run simulation
    FlowMonitorHelper flowmon;
    Ptr<FlowMonitor> monitor = flowmon.InstallAll();

    Ptr<Ipv4FlowClassifier> classifier = DynamicCast<Ipv4FlowClassifier>(flowmon.GetClassifier());

    // Assign a unique ID to this simulation execution
    uint32_t runId =
    GetNextRunId("resilientai_15node_dataset.csv");
    cout << "Dataset run ID: " << runId << endl;

    // Gradually degrade the Node 0 - Node 1 link
    for (uint32_t i = 0; i < degradationSteps; i++){
    double eventTime = failureTime -
        (degradationSteps - i) * degradationInterval;

    uint32_t delayMs = initialDelayMs + i * delayIncrementMs;

    Simulator::Schedule(
        Seconds(eventTime),
        &ChangeLinkDelay,
        failureLink,
        MilliSeconds(delayMs)
    );
}
// Schedule the actual link failure
Simulator::Schedule(Seconds(failureTime),&FailLink, nodes, failureLink, &links, graph,failureNodeA,failureNodeB,sourceNode,destinationNode,serverAddress);

// Schedule the 2nd link failure
Simulator::Schedule(Seconds(secondFailureTime), &FailLink, nodes, secondFailureLink, &links, graph, secondFailureNodeA, secondFailureNodeB, sourceNode, destinationNode, serverAddress);

// Initial AI route selection
Simulator::Schedule(
    Seconds(2.1),
    &RunAiRouting,
    nodes,
    &links,
    graph,
    sourceNode,
    destinationNode,
    serverAddress,
    &controller
);

// AI route recalculation after first failure
Simulator::Schedule(
    Seconds(failureTime + 0.01),
    &RunAiRouting,
    nodes,
    &links,
    graph,
    sourceNode,
    destinationNode,
    serverAddress,
    &controller
);

// AI route recalculation after second failure
Simulator::Schedule(
    Seconds(secondFailureTime + 0.01),
    &RunAiRouting,
    nodes,
    &links,
    graph,
    sourceNode,
    destinationNode,
    serverAddress,
    &controller
);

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
    if (tuple.destinationPort != 9){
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

    
dataset.close();
    monitor->SerializeToXmlFile(
    "first-network-flowmon.xml",
    true,
    true
);
    Simulator::Destroy();

    cout << "Simulation completed successfully!"
              << endl;

    return 0;
}
