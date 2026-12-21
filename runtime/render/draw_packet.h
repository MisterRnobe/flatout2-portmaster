#pragma once
#include "frame_commands.h"
#include "../scene/material_batch.h"

namespace fo2render {
// Standalone geometry only. All material draws enter through OpScene.
inline DrawRange materialRange(const fo2scene::MaterialBatch& batch) {
    return {batch.strip ? Primitive::TriangleStrip : Primitive::Triangles,
            batch.start,batch.count(),batch.base,bool(batch.indexed)};
}
struct DrawPacket {
    enum class Route : uint8_t { Bound, Inline };
    Route route=Route::Bound;
    bool indexed:1;
    bool fan:1;
    uint8_t topology=uint8_t(Primitive::Triangles);
    uint32_t start=0,elements=0;
    int32_t base=0;
    uint32_t stride=0,vertexBytes=0,indexBytes=0;
    DrawPacket() : indexed(false),fan(false) {}
    explicit DrawPacket(const DrawRange& r)
        : route(r.stride ? Route::Inline : Route::Bound),indexed(r.indexed),fan(r.fan),
          topology(uint8_t(r.primitive)),start(r.start),elements(r.count),base(r.base),
          stride(r.stride),vertexBytes(r.vertexBytes),indexBytes(r.indexBytes) {}
    DrawRange geometry() const {
        DrawRange r;
        r.primitive=Primitive(topology);
        r.start=start;
        r.base=base;
        r.indexed=indexed;
        r.fan=fan;
        r.count=elements;
        if (route==Route::Inline) {
            r.stride=stride;
            r.vertexBytes=vertexBytes;
            r.indexBytes=indexBytes;
        }
        return r;
    }
};
static_assert(sizeof(DrawPacket)<=9*sizeof(uint32_t));
}
