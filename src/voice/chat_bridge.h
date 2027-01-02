#pragma once
namespace chat {
// Private interface inside the graph host. Install before loading filter
// instances and remove after stopping the graph's audio callbacks.
struct Bridge {
    void *host;
    void (*process)(void *host, int output, unsigned rate, float *left, float *right, unsigned frames,
                    bool muted, bool reset);
};
using GetBridge = Bridge *(*)();
} // namespace chat
