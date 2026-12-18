#pragma once
#include <array>
#include <cstdint>

namespace fo2scene {
// Keep the exact XYZ, diffuse and UV bits, including signed zeros.
struct OverlayBatch {
    using Quad=std::array<uint32_t,24>;
    using Rect=std::array<uint32_t,9>;
    static constexpr unsigned capacity=256;
    std::array<Quad,capacity> data;
    uint32_t count=0;

    static Quad expand(const Rect& r) {
        const auto [x0,y0,x1,y1,u0,v0,u1,v1,color]=r;
        constexpr uint32_t z=0x3f800000;
        return {x0,y0,z,color,u0,v0, x1,y0,z,color,u1,v0,
                x1,y1,z,color,u1,v1, x0,y1,z,color,u0,v1};
    }
    template<class Submit> bool flush(Submit submit) {
        if (!count) return true;
        if (!submit(data.data(),count)) return false;
        count=0;
        return true;
    }
    template<class Submit> bool append(const Quad& quad,Submit submit) {
        if (count==capacity && !flush(submit)) return false;
        data[count++]=quad;
        return true;
    }
};
static_assert(sizeof(OverlayBatch::Quad)==96);
}
