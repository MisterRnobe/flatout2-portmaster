#pragma once
#include "resolved_object.h"
#include "particle_strip.h"

namespace fo2render {
// A resolved draw pins the stream identity. Read the byte range only at
// PrepareSprite, between ordered uploads to the same dynamic buffer.
struct SpriteDraw {
    fo2scene::Sprite kind;
    SpriteParameters parameters;
    MaterialGeometry geometry;
    bool dynamic;
    bool programmed;
    bool strip;
    bool indexed;
    uint32_t start,count;

    SpriteDraw(fo2scene::Sprite sprite,const DrawState& state,const MaterialState& material,
               bool strip,uint32_t start,uint32_t count,bool indexed)
        : kind(sprite),parameters(material.sprite(sprite)),geometry(state.materialGeometry(indexed)),
          dynamic(state.vertices[0].dynamic),programmed(bool(state.vertexProgram)),
          strip(strip),indexed(indexed),start(start),count(count) {}

    SpriteDraw(fo2scene::Sprite sprite,const ResolvedObject& object)
        : SpriteDraw(sprite,object.bindings,object.properties,object.range.strip,
                     object.range.start,object.range.count(),object.range.indexed) {}

    bool candidate() const {
        return programmed && dynamic && geometry.stride==24 && geometry.vertices &&
               geometry.vertices->bytes.size()>=(512u<<10);
    }

    float perspective() const {
        const auto* w=parameters.clip[3];
        return std::fabs(w[0])+std::fabs(w[1])+std::fabs(w[2]);
    }

    // No copy for a valid strip unless diagnostic capture requests one.
    // The returned buffer is local to this draw, never the upload source.
    template<class Observe>
    std::shared_ptr<Buffer> repair(float jump,bool capture,Observe observe) const {
        if (!strip || indexed || !count || !candidate() || !(perspective()>=1e-6f)) return {};
        const auto& source=geometry.vertices->bytes;
        const uint64_t offset=uint64_t(geometry.offset)+uint64_t(start)*24;
        const uint64_t bytes=uint64_t(count)*24;
        if (offset>source.size() || bytes>source.size()-offset) return {};
        const auto* original=source.data()+offset;
        std::shared_ptr<Buffer> copy;
        auto snapshot=[&] {
            copy=std::make_shared<Buffer>();
            copy->transient=true;
            copy->bytes.assign(original,original+bytes);
            return copy->bytes.data();
        };
        const auto changed=repairParticleStrip(original,count,jump,snapshot);
        if (capture && !copy) snapshot();
        observe(original,size_t(bytes),copy.get(),changed);
        return copy;
    }
};
}
