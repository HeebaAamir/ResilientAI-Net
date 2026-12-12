#include "controller-client.h"

#include <nlohmann/json.hpp>

#include <sys/socket.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <sys/time.h>

#include <iostream>
#include <cstring>
#include <limits>

using json = nlohmann::json;
using namespace std;

ControllerClient::ControllerClient(
    const string& host,
    uint16_t port
)
    : m_host(host),
      m_port(port),
      m_socket(-1),
      m_connected(false)
{
}

ControllerClient::~ControllerClient()
{
    Disconnect();
}

bool ControllerClient::Connect()
{
    if (m_connected)
        return true;

    m_socket = socket(AF_INET, SOCK_STREAM, 0);

    if (m_socket < 0)
    {
        cerr << "ERROR: Could not create controller socket." << endl;
        return false;
    }

    // Prevent indefinite waits if the Python controller stops responding.
    struct timeval timeout;
    timeout.tv_sec = 2;
    timeout.tv_usec = 0;

    setsockopt(m_socket, SOL_SOCKET, SO_RCVTIMEO,
               &timeout, sizeof(timeout));
    setsockopt(m_socket, SOL_SOCKET, SO_SNDTIMEO,
               &timeout, sizeof(timeout));

    sockaddr_in server{};
    server.sin_family = AF_INET;
    server.sin_port = htons(m_port);

    if (inet_pton(AF_INET, m_host.c_str(), &server.sin_addr) <= 0)
    {
        cerr << "ERROR: Invalid controller IP address." << endl;
        Disconnect();
        return false;
    }

    if (connect(
        m_socket,
        reinterpret_cast<sockaddr*>(&server),
        sizeof(server)
    ) < 0)
    {
        cerr << "ERROR: Could not connect to Python controller." << endl;
        Disconnect();
        return false;
    }

    m_connected = true;

    cout << "Connected to Python AI controller." << endl;
    return true;
}

void ControllerClient::Disconnect()
{
    if (m_socket >= 0)
    {
        close(m_socket);
        m_socket = -1;
    }

    m_connected = false;
}

bool ControllerClient::IsConnected() const
{
    return m_connected;
}

bool ControllerClient::GetNextHop(
    uint32_t currentNode,
    uint32_t destination,
    const vector<NeighborInfo>& neighbors,
    uint32_t& nextHop
)
{
    if (!m_connected)
        return false;

    try
    {
        json request;

        request["current_node"] = currentNode;
        request["destination"] = destination;
        request["available_neighbors"] = json::array();

        for (const auto& neighbor : neighbors)
        {
            json item;

            item["node_id"] = neighbor.nodeId;
            item["path_cost"] = neighbor.pathCost;
            item["delay_ms"] = neighbor.delayMs;
            item["loss_rate"] = neighbor.lossRate;
            item["queue_occupancy"] = neighbor.queueOccupancy;

            request["available_neighbors"].push_back(item);
        }

        string message = request.dump() + "\n";

        size_t totalSent = 0;

        while (totalSent < message.size())
        {
            ssize_t sent = send(
                m_socket,
                message.data() + totalSent,
                message.size() - totalSent,
                MSG_NOSIGNAL
            );

            if (sent <= 0)
            {
                cerr << "ERROR: Failed to send controller request." << endl;
                Disconnect();
                return false;
            }

            totalSent += static_cast<size_t>(sent);
        }

        string response;
        char buffer[1024];

        while (response.find('\n') == string::npos)
        {
            ssize_t received = recv(
                m_socket,
                buffer,
                sizeof(buffer),
                0
            );

            if (received <= 0)
            {
                cerr << "ERROR: Failed to receive controller response." << endl;
                Disconnect();
                return false;
            }

            response.append(buffer, static_cast<size_t>(received));

            if (response.size() > 65536)
            {
                cerr << "ERROR: Controller response is too large." << endl;
                Disconnect();
                return false;
            }
        }

        size_t newline = response.find('\n');

        json result = json::parse(
            response.substr(0, newline)
        );

        if (!result.contains("next_hop") ||
            (!result["next_hop"].is_number_unsigned() &&
             !result["next_hop"].is_number_integer()))
        {
            cerr << "ERROR: Invalid next_hop response." << endl;
            return false;
        }

        int64_t selectedHop = result["next_hop"].get<int64_t>();

        if (selectedHop < 0 ||
            selectedHop > numeric_limits<uint32_t>::max())
        {
            cerr << "ERROR: Next-hop ID is out of range." << endl;
            return false;
        }

        // Accept only a node that is an available neighbor.
        bool isNeighbor = false;

        for (const auto& neighbor : neighbors)
        {
            if (neighbor.nodeId == static_cast<uint32_t>(selectedHop))
            {
                isNeighbor = true;
                break;
            }
        }

        if (!isNeighbor)
        {
            cerr << "ERROR: Controller selected a node that is not "
                 << "an available neighbor." << endl;
            return false;
        }

        nextHop = static_cast<uint32_t>(selectedHop);

        return true;
    }
    catch (const exception& error)
    {
        cerr << "ERROR: Controller JSON error: "
             << error.what() << endl;

        return false;
    }
}
