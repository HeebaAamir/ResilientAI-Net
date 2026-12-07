build_exec(
    EXECNAME first-network
    SOURCE_FILES
        first-network.cc
        network/topology.cc
        routing/dijkstra.cc
        metrics/metrics.cc
        failures/failure-manager.cc
        controller/controller-client.cc
        routing/ai-routing.cc
    LIBRARIES_TO_LINK
        "${ns3-libs}"
        "${ns3-contrib-libs}"
    EXECUTABLE_DIRECTORY_PATH
        ${CMAKE_OUTPUT_DIRECTORY}/scratch/first-network
)

