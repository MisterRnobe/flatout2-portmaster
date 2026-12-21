#include "thread_stats.h"
#include <array>
#include <atomic>

namespace {
// Thread IDs can be recycled, and teardown can run on a different thread.
// Allocate a token only for producers. Zero always means unassigned.
std::atomic<uint64_t> nextToken{1}, producer{0};
thread_local uint64_t localToken = 0;
std::array<std::atomic<uint64_t>, 14> waits{};
}

void fo2host::noteGameThread() {
    if (producer.load(std::memory_order_relaxed)) return;
    if (!localToken) localToken = nextToken.fetch_add(1, std::memory_order_relaxed);
    uint64_t empty = 0;
    producer.compare_exchange_strong(empty, localToken, std::memory_order_relaxed);
}

void fo2host::clearGameThread() {
    producer.store(0, std::memory_order_relaxed);
}

extern "C" bool nfsIsGameThread() {
    return localToken && producer.load(std::memory_order_relaxed) == localToken;
}

extern "C" void nfsWaitAdd(int kind, uint64_t value) {
    if (kind >= 0 && unsigned(kind) < waits.size())
        waits[kind].fetch_add(value, std::memory_order_relaxed);
}

extern "C" void nfsCsWait(uint32_t, uint64_t ns) {
    nfsWaitAdd(1, ns);
}

uint64_t fo2host::waitTotal(int kind) {
    return kind >= 0 && unsigned(kind) < waits.size() ? waits[kind].load(std::memory_order_relaxed) : 0;
}
