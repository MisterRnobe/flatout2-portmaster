#pragma once
#include "commands.h"

namespace fo2render {
// Counts are vertices or indices, never guest primitive counts.
struct DrawRange {
    Primitive primitive=Primitive::Triangles;
    uint32_t start=0,count=0;
    int32_t base=0;
    bool indexed=false,fan=false;
    // Nonzero stride denotes inline geometry copied into the frame arena.
    uint32_t stride=0,vertexBytes=0,indexBytes=0;
};
struct ClearRegion {
    uint32_t count,flags,argb;
    float depth;
    uint32_t stencil;
};
// Regions are (x, y, width, height) in pixels relative to the selected mip.
// Both fit in the command itself, even when the guest supplied stack rects.
struct SurfaceTransfer {
    using Box=std::array<uint32_t,4>;
    enum class Kind : uint8_t { Upload, Readback, Blit } kind;
    bool linear=false;
    Box source{},destination{};

    static bool fits(const Box& box,uint32_t width,uint32_t height) {
        return box[2] && box[3] && box[0]<=width && box[1]<=height &&
               box[2]<=width-box[0] && box[3]<=height-box[1];
    }
    bool valid(const Image& src,const Image& dst) const {
        if (src.depth || dst.depth) return false;
        if (kind==Kind::Readback) return src.width==dst.width && src.height==dst.height;
        return fits(source,src.width,src.height) && fits(destination,dst.width,dst.height) &&
               (kind==Kind::Blit || (source[2]==destination[2] && source[3]==destination[3]));
    }
};
static_assert(sizeof(SurfaceTransfer)<=9*sizeof(uint32_t));
}
