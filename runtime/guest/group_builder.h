#pragma once
#include "../compat/group_packet.h"
#include "graphics_state.h"
#include "driver_palette.h"
#include <deque>

namespace fo2guest {
inline void setSampling(fo2render::ObjectPipeline::Sampling& s,const fo2render::StateUpdate& u) {
    using namespace gfx;
    const auto v=u.value;
    switch (u.key) {
    case D3DSAMP_ADDRESSU: case D3DSAMP_ADDRESSV: case D3DSAMP_ADDRESSW:
        s.address[u.key-D3DSAMP_ADDRESSU]=GraphicsState::addressMode(v); return;
    case D3DSAMP_MINFILTER: s.minLinear=v!=D3DTEXF_POINT; return;
    case D3DSAMP_MAGFILTER: s.magLinear=v!=D3DTEXF_POINT; return;
    case D3DSAMP_MIPFILTER:
        s.mipLinear=v==D3DTEXF_LINEAR;
        s.mipEnabled=v!=D3DTEXF_NONE;
        return;
    case D3DSAMP_MAXMIPLEVEL: s.minLod=float(v); return;
    case D3DSAMP_MAXANISOTROPY: s.anisotropy=float(v); return;
    case D3DSAMP_MIPMAPLODBIAS: s.bias=GraphicsState::asFloat(v); return;
    case D3DSAMP_SRGBTEXTURE: s.srgb=bool(v); return;
    case 4: case 12: return; // No native border color or element index.
    default: throw std::logic_error("Unsupported object sampler");
    }
}

// Fold producer writes into immutable object descriptions. Only the producer
// sees StateUpdate. Repeated keys and overlapping constant writes become one
// final value per slot, independent of the order of unrelated setters.
class GroupBuilder {
    using Material=fo2render::ObjectMaterial;
    struct Span {
        bool vertex;
        unsigned first,count;
        const float* rows;
    };
    bool publishState=true;
    using Packet=fo2render::GroupPacket;
    std::deque<Packet> packets;
    unsigned used=0;
    Packet* current=nullptr;
    Material material;
    fo2render::ObjectGeometry geometry;
    std::vector<Span> spans,scratch;
    bool dirty=false,styleChanged=true,rowsChanged=true;
    unsigned firstGap=0,firstSlice=0;

    Packet& packet() {
        if (!current) {
            if (used==packets.size()) packets.emplace_back();
            current=&packets[used++];
            current->objects.clear();
            current->uploads.clear();
            current->materials.clear();
            current->raster.clear();
            current->samplers.clear();
            current->gaps.clear();
            current->slices.clear();
            current->inputs=0;
            current->projection=current->driver=current->sprites=current->water=false;
            current->poses.clear();
        }
        return *current;
    }
    void parameters(Span value) {
        const auto end=value.first+value.count;
        if (!value.rows || !value.count || end<value.first || end>(value.vertex ? 256u : 32u))
            throw std::logic_error("Invalid object parameter range");
        rowsChanged=true;
        scratch.clear();
        for (auto s:spans) {
            const auto limit=s.first+s.count;
            if (s.vertex!=value.vertex || limit<=value.first || s.first>=end) {
                scratch.push_back(s);
                continue;
            }
            if (s.first<value.first)
                scratch.push_back({s.vertex,s.first,value.first-s.first,s.rows});
            if (limit>end)
                scratch.push_back({s.vertex,end,limit-end,s.rows+4*(end-s.first)});
        }
        scratch.push_back(value);
        spans.swap(scratch);
    }
    // Only the validated packed-program subset reaches this builder.
    // Decode its numeric keys once on the producer, before the FIFO boundary.
    void pipeline(const fo2render::StateUpdate& u) {
        using namespace gfx;
        auto& p=material.pipeline;
        const auto v=u.value;
        if (u.field==fo2render::StateField::Sampler) {
            auto& s=p.sampling.at(u.slot);
            setSampling(s,u);
            return;
        }
        switch (u.key) {
        case D3DRS_SRCBLEND: p.source=GraphicsState::blendValue(v); break;
        case D3DRS_DESTBLEND: p.destination=GraphicsState::blendValue(v); break;
        case D3DRS_ALPHABLENDENABLE: p.blend=bool(v); break;
        case D3DRS_ZWRITEENABLE: p.depthWrite=bool(v); break;
        case D3DRS_ZFUNC: p.depthCompare=GraphicsState::compareValue(v); break;
        case D3DRS_CULLMODE: p.cull=GraphicsState::cullMode(v); break;
        case D3DRS_ALPHATESTENABLE: p.alphaEnabled=v!=0; break;
        case D3DRS_ALPHAFUNC: p.alphaCompare=GraphicsState::compareValue(v); break;
        case D3DRS_ALPHAREF: p.alphaReference=float(v&255)/255; break;
        default: throw std::logic_error("Unsupported object raster field");
        }
    }
    void bind(const fo2render::StateUpdate& u) {
        using F=fo2render::StateField;
        dirty=true;
        switch (u.field) {
        case F::Stream:
            if (u.slot) throw std::logic_error("Unsupported object stream");
            geometry.vertices=fo2render::ObjectGeometry::Stream{static_cast<BackendGeometry*>(u.resource),u.key,u.value};
            return;
        case F::Indices: geometry.indices=static_cast<BackendGeometry*>(u.resource); return;
        case F::VertexFloat: case F::PixelFloat:
            parameters({u.field==F::VertexFloat,u.slot,u.value,static_cast<const float*>(u.data)});
            return;
        case F::Texture: material.textures.at(u.slot)=static_cast<BackendTexture*>(u.resource); break;
        case F::VertexProgram: material.vertex=static_cast<BackendPipelineResource*>(u.resource); break;
        case F::PixelProgram: material.pixel=static_cast<BackendPipelineResource*>(u.resource); break;
        case F::Declaration: material.layout=static_cast<BackendPipelineResource*>(u.resource); break;
        case F::Sampler: case F::Raster: {
            pipeline(u);
            if (!publishState) break;
            auto& keys=u.field==F::Raster ? current->raster : current->samplers;
            for (auto& key:keys) if (key.slot==u.slot && key.key==u.key) {
                key.value=u.value;
                styleChanged=true;
                return;
            }
            keys.push_back({u.slot,u.key,u.value});
            break;
        }
        default: throw std::logic_error("Unexpected field in object material");
        }
        styleChanged=true;
    }
    void snapshot(fo2scene::MaterialBatch range={}) {
        auto& p=packet();
        if (styleChanged) p.materials.push_back(material);
        if (rowsChanged) {
            firstSlice=unsigned(p.slices.size());
            for (const auto& span:spans)
                materialSlices(span.vertex,span.first,span.rows,span.count,
                    [&](unsigned offset,const float* src,unsigned bytes) {
                        p.slices.push_back({offset,bytes,src});
                    });
            firstGap=unsigned(p.gaps.size());
            for (const auto& span:spans)
                unmappedRows(span.vertex,span.first,span.rows,span.count,
                    [&](unsigned offset,const float* src,unsigned count) {
                        p.gaps.push_back({span.vertex,offset,count,src});
                    });
        }
        p.objects.push_back({range,geometry,unsigned(p.materials.size()-1),firstGap,
                             unsigned(p.gaps.size()),firstSlice,unsigned(p.slices.size()),
                             unsigned(p.uploads.size()),{}});
        dirty=styleChanged=rowsChanged=false;
    }
    void nextPass() {
        material={};
        geometry={};
        spans.clear();
        styleChanged=rowsChanged=true;
        dirty=false;
    }
public:
    GroupBuilder()=default;
    explicit GroupBuilder(bool publish):publishState(publish) {}
    bool empty() const { return !current; }
    void append(const fo2render::StateUpdate& u) { ++packet().inputs; bind(u); }
    void append(fo2render::MaterialRun run) {
        ++packet().inputs;
        for (unsigned i=0;i<run.count;++i) bind(run.fields[i]);
    }
    void append(fo2render::GroupUpload upload) {
        ++packet().inputs;
        current->uploads.push_back(upload);
        dirty=true;
    }
    void append(const fo2scene::MaterialBatch& batch,const fo2render::MaterialSampling* sampling=nullptr,
                const DriverPalette* palette=nullptr) {
        ++packet().inputs;
        using P=fo2scene::GroupProgram;
        if (publishState && batch.triangles && batch.program==P::Water) current->water=true;
        if (publishState && batch.triangles && fo2scene::spriteCandidate(batch.program)) current->sprites=true;
        if (publishState && batch.triangles &&
            (batch.program==P::ShadowProjection || batch.program==P::Modulate))
            current->projection=true;
        if (batch.program==P::Driver || batch.program==P::DriverMask) current->driver=true;
        snapshot(batch);
        if (palette) {
            if (batch.program!=P::Driver && batch.program!=P::DriverMask)
                throw std::logic_error("Driver palette on unrelated material");
            current->poses.push_back(palette->snapshot());
            current->objects.back().pose=unsigned(current->poses.size());
        }
        current->objects.back().sampling=sampling;
    }
    const Packet* seal(fo2scene::MaterialTraversal traversal=fo2scene::MaterialTraversal::Ordinary) {
        if (!current) return nullptr;
        if (dirty) snapshot();
        current->publishState=publishState;
        current->traversal=traversal;
        auto* result=current;
        current=nullptr;
        nextPass();
        return result;
    }
    void reset() {
        if (current) throw std::logic_error("Unpublished objects at arena reset");
        used=0;
    }
};
}
