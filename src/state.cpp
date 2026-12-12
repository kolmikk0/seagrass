// seagrass — shared mutable state + small pure helpers.
#include "app.h"

#include <chrono>
#include <random>
#include <vector>

namespace sg {

// The single, process-wide application state shared by every module (see
// app.h). Atomics carry the cross-thread fields; plain fields are only touched
// by the window worker thread.
App g;

// Set by the SIGUSR1 signal handler, drained by the window loop.
volatile sig_atomic_t g_dump_request = 0;

// Total pause duration in seconds, from the configurable hour/min/sec settings.
double pause_total_seconds() {
    return double(g.cfg.pause_hours * 3600 + g.cfg.pause_minutes * 60 +
                  g.cfg.pause_seconds);
}

// Pick a random entry from a message pool separated by three newlines (\n\n\n).
std::string pick_random_message(const char *pool) {
    std::vector<std::string> entries;
    std::string s = pool ? pool : "";
    size_t start = 0;
    while (true) {
        size_t sep = s.find("\n\n\n", start);
        if (sep == std::string::npos) {
            std::string last = s.substr(start);
            if (!last.empty())
                entries.push_back(last);
            break;
        }
        std::string e = s.substr(start, sep - start);
        if (!e.empty())
            entries.push_back(e);
        start = sep + 3;
    }
    if (entries.empty())
        return std::string("Take a break.");
    auto gen = std::mt19937(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    std::uniform_int_distribution<size_t> dist(0, entries.size() - 1);
    return entries[dist(gen)];
}

} // namespace sg
