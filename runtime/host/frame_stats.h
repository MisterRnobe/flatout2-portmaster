#pragma once
#include <cstdint>

namespace fo2host {
// Publish once at the backend's presentation point, never on queue submission.
uint32_t publishFrame();
bool toggleFps();
bool fpsVisible();
void requestDerbyBenchmark();
bool derbyBenchmarkActive();
void finishDerbyBenchmark();
}
