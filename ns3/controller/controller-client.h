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
        uint32_t& nextHop
    );

private:
    std::string m_host;
    uint16_t m_port;
    int m_socket;
    bool m_connected;
};

#endif
