#pragma once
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

template<class Params> struct InstanceBatch {
    // Stay below the inline Metal argument size limit.
    static constexpr size_t capacity=4095/sizeof(Params);
    static_assert(capacity>0);
    Params data[capacity];
    size_t count=0;

    // The caller flushes at a material, encoder or tile boundary.
    bool append(const Params& params, bool enabled, const InstanceGeometry& current,
                const InstanceGeometry* next) {
        data[count++]=params;
        return enabled && count<capacity && next && current==*next;
    }
    size_t finish() {
        size_t n=count;
        count=0;
        return n;
    }
};
}
