#pragma once
#include "frame_commands.h"
#include "../scene/material_batch.h"

namespace fo2render {
// One trivially copyable payload for the frame arena. Material packets
// store the number of triangles, other routes store vertices or indices.
struct DrawPacket {
    enum class Route : uint8_t { Bound, Inline, Material };
    Route route=Route::Bound;
    bool indexed:1;
    bool fan:1;
    uint8_t topology=uint8_t(Primitive::Triangles);
    uint8_t program=0;
    uint32_t start=0,elements=0;
    int32_t base=0;
    uint32_t stride=0,vertexBytes=0,indexBytes=0;
    uint32_t minimum=0,vertices=0;
    DrawPacket() : indexed(false),fan(false) {}
    explicit DrawPacket(const DrawRange& r)
        : route(r.stride ? Route::Inline : Route::Bound),indexed(r.indexed),fan(r.fan),
          topology(uint8_t(r.primitive)),start(r.start),elements(r.count),base(r.base),
          stride(r.stride),vertexBytes(r.vertexBytes),indexBytes(r.indexBytes) {}
    explicit DrawPacket(const fo2scene::MaterialBatch& b)
        : route(Route::Material),indexed(b.indexed),fan(false),
          topology(uint8_t(b.strip ? Primitive::TriangleStrip : Primitive::Triangles)),
          program(uint8_t(b.program)),start(b.start),elements(b.triangles),base(b.base),
          minimum(b.minimum),vertices(b.vertices) {}
    fo2scene::MaterialBatch batch() const {
        return {indexed,Primitive(topology)==Primitive::TriangleStrip,start,elements,base,
                minimum,vertices,fo2scene::GroupProgram(program)};
    }
    DrawRange geometry() const {
        DrawRange r;
        r.primitive=Primitive(topology);
        r.start=start;
        r.base=base;
        r.indexed=indexed;
        r.fan=fan;
        r.count=route==Route::Material ? batch().count() : elements;
        if (route==Route::Inline) {
            r.stride=stride;
            r.vertexBytes=vertexBytes;
            r.indexBytes=indexBytes;
        }
        return r;
    }
};
static_assert(uint32_t(fo2scene::GroupProgram::Tinted2x)<=255);
static_assert(sizeof(DrawPacket)<=9*sizeof(uint32_t));
}
