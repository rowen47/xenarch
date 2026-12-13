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

static long write_stdout(const char* buffer, unsigned long size) {
    register long a0 __asm__("a0") = 1;
    register const char* a1 __asm__("a1") = buffer;
    register unsigned long a2 __asm__("a2") = size;
    register long a7 __asm__("a7") = 64;
    __asm__ volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a7) : "memory");
    return a0;
}

int guest_main(void) {
    static const char digits[] = "0123456789abcdef";
    char output[17];
    unsigned long digest = 14695981039346656037UL;
    build_graph();
    for (unsigned round = 0; round < rounds; ++round) {
        shortest_paths((round * 37 + 11) % nodes);
        for (unsigned u = 0; u < nodes; ++u) {
            digest ^= distances[u];
            digest *= 1099511628211UL;
        }
    }
    for (unsigned i = 0; i < 16; ++i) {
        output[i] = digits[(digest >> ((15 - i) * 4)) & 15];
    }
    output[16] = '\n';
    return write_stdout(output, sizeof(output)) == (long)sizeof(output) ? 0 : 1;
}
