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
struct SurfaceTransfer {
    enum class Kind { Upload, Readback, Blit, TextureCopy } kind;
    bool sourceRect=false,destinationRect=false,linear=false;
    int32_t x=0,y=0;
};
}
