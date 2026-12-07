#ifndef DIJKSTRA_H
#define DIJKSTRA_H

#include <vector>

void AddEdge(std::vector<std::vector<int>>& graph, int u, int v, int weight);

std::vector<int> dijkstra(std::vector<std::vector<int>> graph, int src, int destination);

#endif

