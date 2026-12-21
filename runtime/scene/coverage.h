#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <time.h>
#include <array>
#include <map>
#include <string_view>

namespace fo2scene::coverage {
inline bool enabled() {
    static const char* value = std::getenv("FO2_SCENE_STATS");
    static const bool on = value && !std::strcmp(value, "1");
    return on;
}

inline bool inventory() {
    static const bool on=[] {
        auto value=std::getenv("FO2_SCENE_INVENTORY");
        return value && !std::strcmp(value,"1");
    }();
    return on;
}
struct Counts {
    uint64_t draws = 0, triangles = 0, ns = 0;
    void record(uint64_t tris) { ++draws; triangles += tris; }
};
inline uint64_t triangles(bool list, bool strip, uint32_t count, uint32_t instances) {
    return uint64_t(list ? count / 3 : strip && count >= 3 ? count - 2 : 0) * instances;
}
inline double share(uint64_t part, uint64_t total) {
    return total ? 100.0 * part / total : 0;
}
struct Window {
    Counts native, terrain, renderer, legacy, driver, noDepth, blended, tested, opaque;
    unsigned frames = 0;
    // Keep shader pairs separate when a program is reused with different
    // vertex layouts or render states. Counts only include encoded draws.
    using Key=std::array<uint64_t,4>;
    std::map<std::pair<Key,std::string_view>,Counts> programs;
    void recordProgram(uint64_t tris,uint64_t vs,uint64_t ps,unsigned stride,
                       unsigned flags,std::string_view kind) {
        programs[{{vs,ps,stride,flags},kind}].record(tris);
    }

    void recordNative(uint64_t tris, bool layered) {
        native.record(tris);
        if (layered) terrain.record(tris);
    }

    void recordLegacy(uint64_t tris, bool skin, bool depth, bool blend, bool alphaTest) {
        legacy.record(tris);
        Counts& group = skin ? driver : !depth ? noDepth : blend ? blended : alphaTest ? tested : opaque;
        group.record(tris);
    }

    void present(bool racing) {
        if (racing && ++frames < 120) return;
        if (racing) {
            double f = frames;
            for (auto& [group,c]:programs) {
                auto& [k,kind]=group;
                std::fprintf(stderr,"[FO2 DRAWS] %.*s vs=%016llx ps=%016llx stride=%u state=%02x draws=%.2f tris=%.1f\n",
                    int(kind.size()),kind.data(),(unsigned long long)k[0],(unsigned long long)k[1],
                    unsigned(k[2]),unsigned(k[3]),c.draws/f,c.triangles/f);
            }
            if (!enabled() && inventory()) { *this={}; return; }
            std::fprintf(stderr,
                "[FO2 COVERAGE] frames=%u avg(draws,tris,cpu_ms) native=%.1f,%.0f,%.3f "
                "fallback=%.1f,%.0f,%.3f native_pct=%.1f,%.1f,%.1f "
                "fallback_draws driver=%.1f no_depth=%.1f blend=%.1f alpha_test=%.1f opaque=%.1f terrain(draws,tris)=%.1f,%.0f renderer(draws,tris)=%.1f,%.0f fallback_total=%llu\n",
                frames, native.draws/f, native.triangles/f, native.ns/f/1e6,
                legacy.draws/f, legacy.triangles/f, legacy.ns/f/1e6,
                share(native.draws,native.draws+legacy.draws),
                share(native.triangles,native.triangles+legacy.triangles),
                share(native.ns,native.ns+legacy.ns),
                driver.draws/f, noDepth.draws/f, blended.draws/f, tested.draws/f, opaque.draws/f,
                terrain.draws/f, terrain.triangles/f, renderer.draws/f, renderer.triangles/f,
                (unsigned long long)legacy.draws);
        }
        *this = {};
    }
};
inline thread_local Window window;

struct Timer {
    static uint64_t now() {
        timespec t{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
        return uint64_t(t.tv_sec)*1000000000 + t.tv_nsec;
    }
    Counts* path;
    uint64_t start;
    explicit Timer(Counts& counts) : path(enabled() ? &counts : nullptr), start(path ? now() : 0) {}
    ~Timer() { if (path) path->ns += now()-start; }
};
}
