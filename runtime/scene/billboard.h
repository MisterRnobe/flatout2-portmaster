#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace fo2scene {
// Horizontal right vector from world up crossed with the view direction.
// Match the original double-precision normalization before storing floats.
struct BillboardRight { float x,z; };
inline BillboardRight billboardRight(float forwardX,float forwardZ) {
    const double length2=double(forwardX)*forwardX+double(forwardZ)*forwardZ;
    if (!(length2>1.e-6f)) return {1,0};
    const double scale=1.0/std::sqrt(length2);
    return {float(forwardZ*scale),float(-forwardX*scale)};
}

struct BillboardPass { uint32_t blend,threshold,flags,depth; };
inline std::array<BillboardPass,2> billboardPasses(uint32_t blend,uint32_t threshold,uint32_t flags) {
    // First write depth for solid pixels, then blend the edges without depth writes.
    return {{{0,192,(flags&~2u)|64u,4},{blend,threshold,flags|66u,2}}};
}

struct Billboard {
    float x,y,z,halfWidth,halfHeight;
    uint32_t uv,color;
};
struct BillboardVertex {
    float x,y,z;
    uint32_t color;
    float u,v;
};
using BillboardQuad=std::array<BillboardVertex,4>;
static_assert(sizeof(Billboard)==28 && sizeof(BillboardQuad)==96);

inline BillboardQuad billboardQuad(const Billboard& b,float rightX,float rightZ,uint32_t alpha) {
    const float dx=rightX*b.halfWidth,dz=rightZ*b.halfWidth;
    const float top=b.y+b.halfHeight,bottom=b.y-b.halfHeight;
    const auto color=(b.color&0xffffffu)|alpha;
    // Atlas coordinates are packed in sixteenths, including the far edge (16).
    auto uv=[&](unsigned shift){ return ((b.uv>>shift)&31u)*(1.f/16.f); };
    return {{{b.x-dx,top,b.z-dz,color,uv(0),uv(8)},
             {b.x+dx,top,b.z+dz,color,uv(16),uv(8)},
             {b.x+dx,bottom,b.z+dz,color,uv(16),uv(24)},
             {b.x-dx,bottom,b.z-dz,color,uv(0),uv(24)}}};
}

struct BillboardBatch {
    struct Entry { uint32_t depth,alpha; Billboard mesh; };
    std::vector<Entry> entries;
    void sort() {
        std::stable_sort(entries.begin(),entries.end(),[](const Entry& a,const Entry& b){
            return a.depth>b.depth;
        });
    }
};
}
