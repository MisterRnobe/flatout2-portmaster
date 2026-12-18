#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace fo2scene {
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
