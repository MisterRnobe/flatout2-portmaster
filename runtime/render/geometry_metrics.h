#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace fo2render {
// Bytes written at CPU boundaries. Uploads to Metal have separate counters.
struct GeometryMetrics {
    using Count=std::atomic<uint64_t>;
    Count arena{},storage{},registry{},clone{},guestZero{},storageZero{},registryZero{};
    Count mesh{},matched{},cache{},motion{},pose{},strip{},repair{};
    void report(uint64_t frame,bool race) {
        auto take=[](Count& c) { return static_cast<unsigned long long>(c.exchange(0)); };
        std::fprintf(stderr,"[FO2 GEOMETRY] frame=%llu racing=%d arena=%llu storage=%llu registry=%llu clone=%llu guestZero=%llu storageZero=%llu registryZero=%llu mesh=%llu matched=%llu cache=%llu motion=%llu pose=%llu strip=%llu repair=%llu\n",
            static_cast<unsigned long long>(frame),int(race),take(arena),take(storage),take(registry),take(clone),
            take(guestZero),take(storageZero),take(registryZero),take(mesh),take(matched),take(cache),take(motion),
            take(pose),take(strip),take(repair));
    }
};
inline GeometryMetrics* geometryMetrics() {
    static GeometryMetrics stats;
    static const bool enabled=std::getenv("FO2_BUFFER_STATS")!=nullptr;
    return enabled ? &stats : nullptr;
}
}
