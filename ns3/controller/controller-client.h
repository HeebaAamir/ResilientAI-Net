#ifndef CONTROLLER_CLIENT_H
#define CONTROLLER_CLIENT_H

#include "../network/network-types.h"

#include <cstdint>
#include <string>
#include <vector>

struct NeighborInfo
{
    uint32_t nodeId;
    double delayMs;
    double lossRate;
    uint32_t queueOccupancy;
    int pathCost;
    uint32_t linkId = UINT32_MAX;
    double weight = 0.0;
};

class ControllerClient
{
public:
    ControllerClient(
        const std::string& host = "127.0.0.1",
        uint16_t port = 5000
    );

    ~ControllerClient();

    bool Connect();
    void Disconnect();

    bool IsConnected() const;

    bool GetNextHop(
        uint32_t currentNode,
        uint32_t destination,
        const std::vector<NeighborInfo>& neighbors,
        uint64_t previousDecisionId,
        bool trackFeedback,
        double simulationTime,
        uint32_t& nextHop,
        uint64_t& decisionId
    );

    bool SendFeedback(
        uint64_t decisionId,
        uint32_t previousNode,
        uint32_t selectedNextHop,
        uint32_t destination,
        bool delivered
    );

private:
    bool ReceiveLine(std::string& line);

    std::string m_host;
    uint16_t m_port;
    int m_socket;
    bool m_connected;
    uint64_t m_nextDecisionId;
    std::string m_receiveBuffer;
};

#endif
