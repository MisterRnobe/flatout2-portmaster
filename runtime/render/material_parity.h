#pragma once
#include "resolved_object.h"
#include <cstring>
#include <tuple>

namespace fo2render {
// Audit only. Compare native values, never padding, refcounts or backend keys.
inline bool samePipeline(const PipelineState& a,const PipelineState& b) {
    auto fields=[](const PipelineState& p) {
        const auto& r=p.raster;
        return std::tie(p.separateAlpha,p.colorSrgb,p.srgbMask,p.alpha.enabled,p.alpha.compare,
            p.alpha.reference,p.fog.enabled,p.fog.mode,p.fog.start,p.fog.end,p.fog.density,p.fog.color,
            r.scissorOn,r.depthOn,r.depthWrite,r.blendOn,r.depthCompare,r.cull,r.fill,r.colorMask,
            r.src,r.dst,r.srcAlpha,r.dstAlpha,r.blend,r.blendAlpha,r.stencilOn,r.stencilCompare,
            r.stencilFail,r.stencilDepthFail,r.stencilPass,r.backStencilCompare,r.backStencilFail,
            r.backStencilDepthFail,r.backStencilPass,r.twoSidedStencil,r.stencilRead,r.stencilWrite,
            r.stencilRef,r.depthBias,r.slopeBias);
    };
    // DrawState::bindRaster replaces the embedded viewport and scissor.
    if (fields(a)!=fields(b) || std::memcmp(a.raster.blendColor,b.raster.blendColor,sizeof a.raster.blendColor))
        return false;
    auto sampling=[](const Sampler& s) {
        return std::tie(s.address[0],s.address[1],s.address[2],s.minLinear,s.magLinear,
                        s.mipLinear,s.mipEnabled,s.lodBias,s.maxAnisotropy,s.minLod);
    };
    for (unsigned i=0;i<a.samplers.size();++i)
        if (sampling(a.samplers[i])!=sampling(b.samplers[i])) return false;
    return true;
}

inline const char* materialDifference(const ResolvedObject& object,const DrawState& other,
                                      const MaterialState& properties) {
    const auto& b=object.bindings;
    if (!b.rasterPass().sameInputs(other.rasterPass())) return "attachments or region";
    if (!samePipeline(b.pipeline,other.pipeline)) return "pipeline or sampler";
    auto program=[](ProgramId p) { return std::make_pair(p.hash,p.bytes); };
    if (program(b.vertexProgram)!=program(other.vertexProgram) ||
        program(b.pixelProgram)!=program(other.pixelProgram)) return "program";
    auto field=[](const VertexLayout::Field& f) {
        return std::tie(f.stream,f.offset,f.type,f.semantic,f.index,f.supported);
    };
    if (b.layout.size()!=other.layout.size()) return "layout";
    for (unsigned i=0;i<b.layout.size();++i)
        if (field(b.layout.fields[i])!=field(other.layout.fields[i])) return "layout";
    if (b.indexBuffer!=other.indexBuffer || b.indexBytes!=other.indexBytes) return "indices";
    for (unsigned i=0;i<b.sampled.size();++i) {
        const auto& t=b.sampled[i];
        const auto& u=other.sampled[i];
        if (t.image!=u.image || t.renderTarget!=u.renderTarget ||
            t.depthStencil!=u.depthStencil || t.unresolved!=u.unresolved) return "texture";
    }
    for (unsigned i=0;i<b.vertices.size();++i) {
        const auto& r=b.rates[i];
        const auto& s=other.rates[i];
        if (b.vertices[i].data!=other.vertices[i].data || b.vertices[i].dynamic!=other.vertices[i].dynamic ||
            b.offsets[i]!=other.offsets[i] || b.strides[i]!=other.strides[i] ||
            r.instances!=s.instances || r.step!=s.step || r.nonDefault!=s.nonDefault) return "vertices";
    }
    // Material slices are contiguous float4 rows, including unmapped NaN payloads.
    static_assert(sizeof(MaterialState)==(4+4+3+3+7+4+219+3+2+3+2+2+4)*sizeof(MaterialState::Row));
    if (std::memcmp(&object.properties,&properties,sizeof properties)) return "material rows";
    return nullptr;
}
}
