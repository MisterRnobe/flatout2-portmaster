#pragma once
#include "material_bindings.h"
#include "../render/material_selector.h"
#include "../render/frame_commands.h"

namespace fo2scene {
// Movie frames, menu atlases and loading screens share the same 2D
// programs. Classify by input contract, never by asset or screen size.
enum class FrontendPass { None, Color, Modulate, Paint, Diffuse, Flare, Masked, Glass };

inline fo2render::MaterialSelection frontendMaterial(FrontendPass pass) {
    fo2render::MaterialSelection result;
    switch (pass) {
    case FrontendPass::None: break;
    case FrontendPass::Modulate: result.screen=Overlay::Modulate; break;
    case FrontendPass::Color: result.screen=Overlay::Color; break;
    case FrontendPass::Masked: result.screen=Overlay::Masked; break;
    case FrontendPass::Flare: result.screen=Overlay::Flare; break;
    case FrontendPass::Glass: result.pass=VehiclePass::Glass; break;
    case FrontendPass::Paint: result.pass=VehiclePass::FadedPaint; break;
    case FrontendPass::Diffuse: result.lit=LitMaterial::Diffuse; break;
    }
    return result;
}

inline FrontendPass frontendPass(const fo2render::DrawState& s,const float* clip) {
    using namespace fo2render;
    using P=FrontendPass;
    if (!clip || s.rates[0].nonDefault || s.pipeline.raster.stencilOn ||
        !s.layout.matches(0,0,Element::Float3,VertexSemantic::Position)) return P::None;
    const auto vs=s.vertexProgram,ps=s.pixelProgram;
    const auto stride=s.strides[0];
    // Garage draws retain their own depth and blend state. In particular
    // the car glass uses the environment cube even outside a race.
    if (s.depthTarget && s.layout.matches(1,12,Element::Float3,VertexSemantic::Normal)) {
        if (stride==32 && s.layout.matches(2,24,Element::Float2,VertexSemantic::TexCoord)) {
            if (diffuseProgram(vs.hash,vs.bytes,ps.hash,ps.bytes)) return P::Diffuse;
            const auto& raster=s.pipeline.raster;
            if (s.layout.size()==3 && raster.depthOn && raster.blendOn && !s.pipeline.alphaTest() &&
                vehicleProgram(vs.hash,vs.bytes,ps.hash,ps.bytes,stride)==VehiclePass::Glass)
                return P::Glass;
        }
        if (stride==36 && s.layout.matches(2,24,Element::Color,VertexSemantic::Color) &&
            s.layout.matches(3,28,Element::Float2,VertexSemantic::TexCoord) &&
            vehicleProgram(vs.hash,vs.bytes,ps.hash,ps.bytes,stride)==VehiclePass::FadedPaint)
            return P::Paint;
        return P::None;
    }
    // A long pipeline compilation can outlast the host's race heartbeat.
    // Recognize the last two HUD passes by their full input contracts.
    const auto pass=overlayProgram(vs.hash,vs.bytes,ps.hash,ps.bytes,stride,clip+12,false);
    if (pass==Overlay::Masked && s.depthTarget &&
        s.layout.matches(1,12,Element::Float2,VertexSemantic::TexCoord) &&
        s.layout.matches(2,20,Element::Float2,VertexSemantic::TexCoord,1)) return P::Masked;
    if (stride!=24 || !s.layout.matches(1,12,Element::Color,VertexSemantic::Color)) return P::None;
    if (pass==Overlay::Color) return P::Color;
    if (s.layout.matches(2,16,Element::Float2,VertexSemantic::TexCoord)) {
        if (pass==Overlay::Modulate) return P::Modulate;
        if (pass==Overlay::Flare && s.depthTarget) return P::Flare;
    }
    return FrontendPass::None;
}

inline FrontendPass prepareGeometry(const fo2render::DrawState& s,FrontendPass pass,
                               const fo2render::DrawRange& range,fo2render::Draw& draw) {
    using namespace fo2render;
    if (!s.colorTarget || range.fan || range.count<3 ||
        (range.primitive!=Primitive::Triangles && range.primitive!=Primitive::TriangleStrip) ||
        (range.primitive==Primitive::Triangles && range.count%3)) return FrontendPass::None;

    if (pass==FrontendPass::None) return pass;
    const auto geometry=s.materialGeometry(range.indexed);
    if (!geometry.vertices || geometry.offset>geometry.vertices->bytes.size()) return FrontendPass::None;
    const auto capacity=(geometry.vertices->bytes.size()-geometry.offset)/geometry.stride;
    const uint64_t end=uint64_t(range.start)+range.count;
    if (!capacity) return FrontendPass::None;
    if (range.indexed) {
        if (!geometry.indices || (geometry.indexBytes!=2 && geometry.indexBytes!=4) ||
            end>geometry.indices->bytes.size()/geometry.indexBytes) return FrontendPass::None;
    } else if (end>capacity) return FrontendPass::None;

    s.bindTargets(draw);
    const auto inputs=frontendMaterial(pass).inputs();
    if (!bindMaterialInputs(s,draw,inputs)) return FrontendPass::None;
    s.bindRaster(draw);
    draw.origin=Draw::Origin::Scene;
    draw.streams[0]=geometry.vertices;
    draw.offsets[0]=geometry.offset;
    draw.strides[0]=geometry.stride;
    draw.primitive=range.primitive;
    draw.count=range.count;
    if (range.indexed) {
        draw.indices=geometry.indices;
        draw.indexSize=geometry.indexBytes;
        draw.indexStart=range.start;
        draw.baseVertex=range.base;
    } else draw.vertexStart=range.start;
    return pass;
}
inline FrontendPass prepareFrontend(const fo2render::DrawState& s,const float* clip,
                                    const fo2render::DrawRange& range,fo2render::Draw& draw) {
    return prepareGeometry(s,frontendPass(s,clip),range,draw);
}
}
