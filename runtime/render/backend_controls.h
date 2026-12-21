#pragma once

namespace fo2render {
struct TraceScene;

// Available before a session exists. The selected backend supplies one
// immutable table for the lifetime of the process.
struct BackendControls {
    bool (*raceActive)();
    void (*setRaceActive)(bool);
    // On suspension, drain outstanding work and gate further GPU submissions.
    void (*setAppActive)(bool);
    bool (*debugReady)() = nullptr;
    bool (*waterReady)() = nullptr;
    void (*beginRaceBenchmark)() = nullptr;
    void (*diagnosticMark)() = nullptr;
    void (*toggleWaterTrace)() = nullptr;
    void (*toggleSSR)() = nullptr;
    void (*preview)(const TraceScene&, const char*) = nullptr;
};
const BackendControls& backendControls();

inline void publishRaceVisibility(bool visible) {
    // The first race packet can precede the host poll. Only the host
    // clears visibility when leaving a race.
    if (visible && !backendControls().raceActive())
        backendControls().setRaceActive(true);
}
inline bool previewScene(const TraceScene& scene, const char* path) {
    auto preview = backendControls().preview;
    if (!preview || !path || !*path) return false;
    preview(scene, path);
    return true;
}
// Return a negative value for normal game arguments.
int checkBackendArguments(int argc, char** argv, bool fixtures);
#ifndef FO2_NO_GRAPHICS_FIXTURES
int runBackendFixtures(int argc, char** argv);
#endif
static inline int runBackendCheck(int argc, char** argv) {
#ifdef FO2_NO_GRAPHICS_FIXTURES
    return checkBackendArguments(argc, argv, false);
#else
    const int result = checkBackendArguments(argc, argv, true);
    return result < 0 ? runBackendFixtures(argc, argv) : result;
#endif
}
}
