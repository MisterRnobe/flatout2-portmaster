#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace fo2guest {
struct SurfaceInfo { uint32_t width=0,height=0,format=0; };

// Only the full-level, unscaled pairs observed at the game's surface imports.
inline bool packedSurface(SurfaceInfo dst,uint32_t format,const uint8_t* src,size_t bytes,
                          uint32_t pitch,std::vector<uint8_t>& out) {
    constexpr uint32_t bgra=21,bgrx=22,alpha=28;
    if (!src || !dst.width || !dst.height || uint64_t(dst.width)*4>pitch ||
        uint64_t(dst.height-1)*pitch+uint64_t(dst.width)*4>bytes) return false;
    if (!((format==bgra && (dst.format==bgra || dst.format==alpha)) ||
          (format==bgrx && dst.format==bgrx))) return false;
    const uint32_t stride=dst.width*(dst.format==alpha ? 1 : 4);
    out.resize(size_t(stride)*dst.height);
    for (uint32_t y=0;y<dst.height;++y) {
        auto* row=out.data()+size_t(y)*stride;
        const auto* in=src+size_t(y)*pitch;
        if (format==dst.format) std::memcpy(row,in,stride);
        else {
            for (uint32_t x=0;x<dst.width;++x) row[x]=in[4*x+3];
        }
    }
    return true;
}
}
