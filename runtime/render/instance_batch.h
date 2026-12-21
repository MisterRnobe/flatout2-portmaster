#pragma once
#include "capabilities.h"
#include <cstddef>
#include <cstdint>
#include <tuple>

namespace fo2render {
// Compare resolved byte ranges within a single material and encoder.
// Layout and transform are read separately for each instance.
struct InstanceGeometry {
    uintptr_t vertex,index;
    size_t vertexOffset,indexOffset,count;
    bool strip;
    unsigned cutout;
    auto key() const {
        return std::tie(cutout,vertex,vertexOffset,index,indexOffset,count,strip);
    }
    bool operator<(const InstanceGeometry& other) const { return key()<other.key(); }
    bool operator==(const InstanceGeometry& other) const { return key()==other.key(); }
};

// Only skip entries with no encoded draw. A merged static run is a
// visible entry and therefore terminates the search like any other draw.
template<class Visible>
size_t nextVisible(size_t current,size_t end,Visible visible) {
    size_t i=current+1;
    while (i<end && !visible(i)) ++i;
    return i;
}

template<class Params> struct InstanceBatch {
    // CPU scratch space is bounded even when a backend allows larger batches.
    static constexpr size_t capacity=instanceScratchBytes/sizeof(Params);
    static_assert(capacity>0);
    Params data[capacity];
    size_t count=0;
    const size_t limit=capacity;

    InstanceBatch() = default;
    explicit InstanceBatch(const RenderLimits& limits)
        : limit(std::min<size_t>(capacity,limits.batchSize(sizeof(Params)))) {}

    // The caller flushes at a material, encoder or tile boundary.
    bool append(const Params& params, bool enabled, const InstanceGeometry& current,
                const InstanceGeometry* next) {
        data[count++]=params;
        return enabled && count<limit && next && current==*next;
    }
    size_t finish() {
        size_t n=count;
        count=0;
        return n;
    }
};
}
