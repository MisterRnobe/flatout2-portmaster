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

inline BillboardQuad billboardCorners(const Billboard& b,float dx,float dz,float top,float bottom,uint32_t alpha) {
    const auto color=(b.color&0xffffffu)|alpha;
    // Atlas coordinates are packed in sixteenths, including the far edge (16).
    auto uv=[&](unsigned shift){ return ((b.uv>>shift)&31u)*(1.f/16.f); };
    return {{{b.x-dx,top,b.z-dz,color,uv(0),uv(8)},
             {b.x+dx,top,b.z+dz,color,uv(16),uv(8)},
             {b.x+dx,bottom,b.z+dz,color,uv(16),uv(24)},
             {b.x-dx,bottom,b.z-dz,color,uv(0),uv(24)}}};
}

inline BillboardQuad billboardQuad(const Billboard& b,float rightX,float rightZ,uint32_t alpha) {
    return billboardCorners(b,rightX*b.halfWidth,rightZ*b.halfWidth,b.y+b.halfHeight,b.y-b.halfHeight,alpha);
}

struct FoliageTransform {
    float matrix[16],width,height;
};

inline BillboardQuad foliageQuad(const Billboard& local,const FoliageTransform& pose,
                                 BillboardRight right,uint32_t color,uint32_t alpha) {
    auto transform=[&](const float* m) {
        return float(double(local.x)*m[0]+double(local.y)*m[4]+double(local.z)*m[8]+m[12]);
    };
    const auto* m=pose.matrix;
    Billboard b{transform(m),transform(m+1),transform(m+2),local.halfWidth,local.halfHeight,local.uv,color};
    // 554D1F stores the height as a float for the lower edge but keeps
    // the unrounded product for the upper edge.
    const double w=double(b.halfWidth)*pose.width,h=double(b.halfHeight)*pose.height;
    return billboardCorners(b,float(w*right.x),float(w*right.z),float(b.y+h),b.y-float(h),alpha);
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
