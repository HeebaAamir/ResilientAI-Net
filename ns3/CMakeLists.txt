build_exec(
    EXECNAME resilientai-net
    SOURCE_FILES
        first-network.cc
        network/topology.cc
        routing/dijkstra.cc
        metrics/metrics.cc
        failures/failure-manager.cc
        controller/controller-client.cc
        routing/ai-routing.cc
        routing/ai-routing-protocol.cc
    LIBRARIES_TO_LINK
        "${ns3-libs}"
        "${ns3-contrib-libs}"
    EXECUTABLE_DIRECTORY_PATH
        ${CMAKE_OUTPUT_DIRECTORY}/scratch/resilientai-net
)

