#include "dijkstra.h"

#include <iostream>
#include <climits>
#include <algorithm>

using namespace std;

void AddEdge(vector<vector<int>>& graph, int u, int v, int weight)
{
    graph[u][v] = weight;
    graph[v][u] = weight;
}

vector<int> dijkstra(vector<vector<int>> graph, int src, int destination)
{
    int V = graph.size();

    vector<int> dist(V, INT_MAX);
    vector<bool> visited(V, false);
    vector<int> parent(V, -1);

    dist[src] = 0;

    for (int count = 0; count < V - 1; count++)
    {
        int u = -1;

        for (int i = 0; i < V; i++)
        {
            if (!visited[i] &&
                (u == -1 || dist[i] < dist[u]))
            {
                u = i;
            }
        }

        if (u == -1 || dist[u] == INT_MAX)
            break;

        visited[u] = true;

        for (int v = 0; v < V; v++)
        {
            if (graph[u][v] != 0 && !visited[v])
            {
                int newDist = dist[u] + graph[u][v];

                if (newDist < dist[v])
                {
                    dist[v] = newDist;
                    parent[v] = u;
                }
            }
        }
    }

    if (dist[destination] == INT_MAX)
    {
        cout << "Destination is unreachable" << endl;
        return {};
    }

    cout << "Shortest distance: " << dist[destination] << endl;

    vector<int> path;

    for (int node = destination; node != -1; node = parent[node])
    {
        path.push_back(node);
    }

    reverse(path.begin(), path.end());

    return path;
}

