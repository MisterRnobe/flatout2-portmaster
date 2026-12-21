#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace fo2scene {
struct Bounds { float lo[3]{},hi[3]{}; };
using Matrix = std::array<float,16>;
constexpr Matrix identity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};

// Keys are opaque and local to this snapshot. Never retain guest pointers.
struct Instance {
    uint32_t object, sortKey, flags;
    Matrix world;
    uint32_t transformKey=0;
};
struct Batch {
    uint32_t bucket, material, first, count;
};
struct Frame {
    Matrix camera = identity;
    std::vector<Instance> instances;
    std::vector<Batch> batches;
    void clear() { instances.clear(); batches.clear(); camera = identity; }
};

// A material can have multiple passes. Repeated raster submissions must not
// produce duplicate acceleration structure instances.
template<class Raster, class Rays>
void submit(const Frame& frame, Raster raster, Rays rays) {
    for (auto& batch : frame.batches)
        raster(batch, frame.instances.data() + batch.first);
    rays(frame);
}
}
