#include "output.h"

/* Freestanding shortest-path workload. The ring edge makes every vertex reachable. */
enum { nodes = 96, fanout = 4, rounds = 256, infinity = 1000000 };

struct edge {
    unsigned short target;
    unsigned short weight;
};

static struct edge graph[nodes][fanout];
static unsigned distances[nodes];
static unsigned char visited[nodes];

static void build_graph(void) {
    static const unsigned strides[fanout] = {1, 7, 19, 43};
    for (unsigned u = 0; u < nodes; ++u) {
        for (unsigned i = 0; i < fanout; ++i) {
            graph[u][i].target = (unsigned short)((u + strides[i]) % nodes);
            graph[u][i].weight = (unsigned short)(1 + ((u + 11) * (i + 5) + u % 7) % 29);
        }
    }
}

static void shortest_paths(unsigned source) {
    for (unsigned u = 0; u < nodes; ++u) {
        distances[u] = infinity;
        visited[u] = 0;
    }
    distances[source] = 0;

    for (unsigned iteration = 0; iteration < nodes; ++iteration) {
        unsigned best = infinity;
        unsigned selected = nodes;
        for (unsigned u = 0; u < nodes; ++u) {
            if (!visited[u] && distances[u] < best) {
                selected = u;
                best = distances[u];
            }
        }
        if (selected == nodes) return;
        visited[selected] = 1;
        for (unsigned i = 0; i < fanout; ++i) {
            const struct edge edge = graph[selected][i];
            const unsigned candidate = best + edge.weight;
            if (candidate < distances[edge.target]) distances[edge.target] = candidate;
        }
    }
}

int guest_main(void) {
    unsigned long digest = 14695981039346656037UL;
    build_graph();
    for (unsigned round = 0; round < rounds; ++round) {
        shortest_paths((round * 37 + 11) % nodes);
        for (unsigned u = 0; u < nodes; ++u) {
            digest ^= distances[u];
            digest *= 1099511628211UL;
        }
    }
    return emit_digest(digest);
}
