#include "frame_stats.h"
#include "../render/host_window.h"
#include <atomic>

namespace {
std::atomic<uint32_t> frames{0};
std::atomic<bool> overlay{true}, benchmark{false};
}

uint32_t fo2render::presentedFrames() { return frames.load(); }
uint32_t fo2host::publishFrame() { return ++frames; }

bool fo2host::toggleFps() {
    bool visible = overlay.load();
    while (!overlay.compare_exchange_weak(visible, !visible)) {}
    return !visible;
}

bool fo2host::fpsVisible() { return overlay.load(); }
void fo2host::requestDerbyBenchmark() { benchmark.store(true); }
bool fo2host::derbyBenchmarkActive() { return benchmark.load(); }
void fo2host::finishDerbyBenchmark() { benchmark.store(false); }
