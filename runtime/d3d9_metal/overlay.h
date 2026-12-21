#pragma once
#include "../scene/overlay.h"
#include "scene_program.h"
#include "effects.h"
#include "../render/material_parameters.h"

namespace fo2render::overlay {
using fo2scene::Overlay;

// Modulate shares the sprite program. Each remaining pass has a fixed input
// layout and reads only the constants and textures used by that program.
template<Overlay pass> void bind(Draw& d,const OverlayParameters& parameters) {
    constexpr bool filter=pass==Overlay::Filter, mask=pass==Overlay::Visibility;
    constexpr bool alpha=pass==Overlay::AlphaVisibility;
    constexpr bool color=pass==Overlay::Color, dual=pass==Overlay::Masked;
    static thread_local auto vertex=[] {
        std::string source=sceneProgram::transform;
        source+=R"MSL(
struct In {
    )MSL";
        source+=filter ? "float4 p [[attribute(0)]];" : "float3 p [[attribute(0)]];";
        if (color || pass==Overlay::Flare) source+="float4 bgra [[attribute(2)]];";
        if (!color && !mask) source+="float2 uv [[attribute(3)]];";
        if (dual) source+="float2 uv1 [[attribute(4)]];";
        source+=R"MSL(
};
struct Out { float4 q [[position]]; float4 color [[user(color0)]]; float4 uv [[user(texcoord0)]]; };
vertex Out overlayVS(In v [[stage_in]],constant float4* m [[buffer(0)]],constant float* fx [[buffer(30)]]) {
    Out o;
    o.color=float4(1);
    o.uv=float4(0);
)MSL";
        source+=filter ? "o.q=v.p; o.q.xy+=float2(fx[20],fx[21])*o.q.w;" :
                         "o.q=transformPoint(float4(v.p,1),m,fx);";
        if (color || pass==Overlay::Flare) source+="o.color=v.bgra.zyxw;";
        if (!color && !mask) source+="o.uv.xy=v.uv;";
        if (dual) source+="o.uv.zw=v.uv1;";
        auto shader=sceneProgram::program(true,"overlayVS",source+"return o; }\n");
        return shader;
    }();
    static thread_local auto fragment=[] {
        std::string source=R"MSL(#include <metal_stdlib>
using namespace metal;
struct In { float4 color [[user(color0)]]; float4 uv [[user(texcoord0)]]; };
struct fo2_fragment_Output { float4 oC0 [[color(0)]]; };
fragment fo2_fragment_Output overlayFS(In v [[stage_in]],float4 pos [[position]],
    constant float* fo2fx [[buffer(30)]])MSL";
        if (filter || mask || alpha) source+=",constant float4& k [[buffer(0)]]";
        if (!color && !mask) source+=",texture2d<float> a [[texture(0)]],sampler s [[sampler(0)]]";
        if (dual || pass==Overlay::Flare) source+=",texture2d<float> b [[texture(1)]],sampler t [[sampler(1)]]";
        source+=") { fo2_fragment_Output output;\n";
        if (!color && !mask) source+="float4 tex=a.sample(s,v.uv.xy,bias(fo2fx[32]));\n";
        if (mask) source+="output.oC0=k.wwww;";
        if (alpha) source+="output.oC0=float4(k.www,tex.a);";
        if (filter) source+="output.oC0=tex*k;";
        if (color) source+="output.oC0=v.color;";
        if (dual) source+="output.oC0=float4(tex.rgb,tex.a*b.sample(t,v.uv.zw,bias(fo2fx[33])).a);";
        if (pass==Overlay::Flare)
            source+="output.oC0=float4(tex.rgb*b.sample(t,v.uv.xy,bias(fo2fx[33])).rgb,tex.a*v.color.a);";
        source+=pixelEffects("output.oC0","pos")+"return output;\n}\n";
        return sceneProgram::program(false,"overlayFS",source,(mask || color) ? 0 : (filter || alpha) ? 1 : 3);
    }();
    d.vs=vertex;
    d.ps=fragment;
    d.attributes={{0,0,0,filter ? Element::Float4 : Element::Float3}};
    if (color || pass==Overlay::Flare) d.attributes.push_back({2,0,12,Element::Color});
    if (!color && !mask) d.attributes.push_back({3,0,alpha ? unsigned(d.strides[0]-8) : dual ? 12u : 16u,Element::Float2});
    if (dual) d.attributes.push_back({4,0,20,Element::Float2});
    if constexpr (!filter) storeParameters(d.vsConstants,parameters.clip);
    else d.vsConstants.clear();
    if constexpr (filter) storeParameters(d.psConstants,parameters.filterWeight);
    else if constexpr (mask || alpha) storeParameters(d.psConstants,parameters.visibility);
    else d.psConstants.clear();
}
}
