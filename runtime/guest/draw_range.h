#pragma once
#include "../render/frame_commands.h"

namespace fo2guest {
// Only the guest boundary interprets D3D primitive codes. Reject overflows
// before sizing the frame-arena copy or expanding a fan to triangle indices.
inline bool drawRange(uint32_t type,uint32_t start,uint32_t n,int32_t base,bool indexed,
                      fo2render::DrawRange& out) {
    using P=fo2render::Primitive;
    fo2render::DrawRange range{};
    uint64_t count=n;
    switch (type) {
    case 1: range.primitive=P::Points;break;
    case 2: range.primitive=P::Lines;count*=2;break;
    case 3: range.primitive=P::LineStrip;count+=1;break;
    case 4: range.primitive=P::Triangles;count*=3;break;
    case 5: range.primitive=P::TriangleStrip;count+=2;break;
    case 6:
        if (n>UINT32_MAX/3) return false;
        range.fan=true;count+=2;break;
    default: return false;
    }
    if (!n) count=0;
    if (count>UINT32_MAX-start) return false;
    range.start=start;
    range.count=uint32_t(count);
    range.indexed=indexed;
    range.base=indexed ? base : 0;
    out=range;
    return true;
}
inline bool inlineGeometry(fo2render::DrawRange& range,uint32_t stride,uint64_t vertices,uint32_t indexSize) {
    if (!stride || !range.count || vertices>UINT32_MAX/stride ||
        (range.indexed ? (indexSize!=2 && indexSize!=4) : indexSize!=0) ||
        uint64_t(range.count)*indexSize>UINT32_MAX) return false;
    range.stride=stride;
    range.vertexBytes=uint32_t(vertices)*stride;
    range.indexBytes=range.count*indexSize;
    return true;
}
}
