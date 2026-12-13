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
      m_connected(false),
      m_nextDecisionId(1)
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
    timeout.tv_sec = 30;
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
    m_receiveBuffer.clear();
}

bool ControllerClient::IsConnected() const
{
    return m_connected;
}

bool ControllerClient::ReceiveLine(string& line)
{
    if (!m_connected)
        return false;

    while (true)
    {
        size_t newline = m_receiveBuffer.find('\n');

        if (newline != string::npos)
        {
            line = m_receiveBuffer.substr(0, newline);
            m_receiveBuffer.erase(0, newline + 1);
            return true;
        }

        if (m_receiveBuffer.size() > 65536)
        {
            cerr << "ERROR: Controller response is too large." << endl;
            Disconnect();
            return false;
        }

        char buffer[1024];
        ssize_t received = recv(m_socket, buffer, sizeof(buffer), 0);

        if (received <= 0)
        {
            if (received == 0)
            {
                cerr << "ERROR: Controller closed the connection (recv returned 0)." << endl;
            }
            else
            {
                cerr << "ERROR: Controller receive failed: "
                     << strerror(errno) << " (errno=" << errno << ")." << endl;
            }

            Disconnect();
            return false;
        }

        m_receiveBuffer.append(buffer, static_cast<size_t>(received));
    }
}

bool ControllerClient::GetNextHop(
    uint32_t currentNode,
    uint32_t destination,
    const vector<NeighborInfo>& neighbors,
    uint64_t previousDecisionId,
    bool trackFeedback,
    double simulationTime,
    uint32_t& nextHop,
    uint64_t& decisionId
)
{
    if (!m_connected)
        return false;

    try
    {
        json request;

        decisionId = m_nextDecisionId++;
        request["decision_id"] = decisionId;
        request["current_node"] = currentNode;
        request["destination"] = destination;
        request["previous_decision_id"] = previousDecisionId;
        request["track_feedback"] = trackFeedback;
        request["simulation_time"] = simulationTime;
        request["available_neighbors"] = json::array();

        for (const auto& neighbor : neighbors)
        {
            json item;

            item["node_id"] = neighbor.nodeId;
            item["path_cost"] = neighbor.pathCost;
            item["delay_ms"] = neighbor.delayMs;
            item["loss_rate"] = neighbor.lossRate;
            item["queue_occupancy"] = neighbor.queueOccupancy;
            item["link_id"] = neighbor.linkId;
            item["weight"] = neighbor.weight;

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
        if (!ReceiveLine(response))
            return false;

        json result = json::parse(response);

        if (!result.contains("decision_id") ||
            result["decision_id"].get<uint64_t>() != decisionId)
        {
            cerr << "ERROR: Controller decision ID mismatch. "
                 << "Expected=" << decisionId
                 << ", received="
                 << (result.contains("decision_id")
                     ? result["decision_id"].dump()
                     : "MISSING")
                 << ", response=" << result.dump()
                 << endl;
            return false;
        }

        if (result.value("no_route", false))
        {
            return false;
        }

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

bool ControllerClient::SendFeedback(
    uint64_t decisionId,
    uint32_t previousNode,
    uint32_t selectedNextHop,
    uint32_t destination,
    bool delivered
)
{
    if (!m_connected)
        return false;

    try
    {
        json request;
        request["type"] = "feedback";
        request["decision_id"] = decisionId;
        request["previous_node"] = previousNode;
        request["selected_next_hop"] = selectedNextHop;
        request["destination"] = destination;
        request["delivered"] = delivered;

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
                cerr << "ERROR: Failed to send feedback." << endl;
                Disconnect();
                return false;
            }

            totalSent += static_cast<size_t>(sent);
        }

        // Feedback is fire-and-forget; the Python server sends no ACK.
        return true;
    }
    catch (const exception& error)
    {
        cerr << "ERROR: Feedback communication failed: "
             << error.what() << endl;
        return false;
    }
}
