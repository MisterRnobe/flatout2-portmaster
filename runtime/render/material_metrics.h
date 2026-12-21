#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace fo2render {
inline bool materialReuseEnabled() {
    static const bool enabled=std::getenv("FO2_MATERIAL_BASELINE")==nullptr;
    return enabled;
}

// Classification runs on the producer. Count hits and misses separately
// so a sample boundary cannot split one lookup between two reports.
struct MaterialNames {
    std::atomic<uint64_t> misses{},hits{};
};
inline MaterialNames& materialNames() {
    static MaterialNames names;
    return names;
}
inline void recordMaterialName(bool hit) {
    static const bool enabled=std::getenv("FO2_BUFFER_STATS")!=nullptr;
    if (enabled) {
        auto& names=materialNames();
        ++(hit ? names.hits : names.misses);
    }
}
struct MaterialStats {
    uint64_t pipeline=0,pipelineHits=0,depth=0,depthHits=0,sampler=0,samplerHits=0;
    uint64_t constants=0,constantHits=0,savedBytes=0;
    void report(uint64_t frame,bool race) {
        using U=unsigned long long;
        auto& names=materialNames();
        const auto hits=names.hits.exchange(0);
        std::fprintf(stderr,"[FO2 MATERIAL CACHE] frame=%llu racing=%d enabled=%d names=%llu nameHits=%llu pipeline=%llu pipelineHits=%llu depth=%llu depthHits=%llu sampler=%llu samplerHits=%llu constants=%llu constantHits=%llu savedBytes=%llu\n",
            U(frame),int(race),int(materialReuseEnabled()),U(names.misses.exchange(0)+hits),U(hits),
            U(pipeline),U(pipelineHits),U(depth),U(depthHits),U(sampler),U(samplerHits),
            U(constants),U(constantHits),U(savedBytes));
        *this={};
    }
};
}
