#pragma once
#include "effects.h"
#include "scene_program.h"
#include "../render/material_state.h"
#include "../render/vertex_layout.h"
#include "../scene/material_inputs.h"

namespace fo2render {
// Preserve the submitted strip, including the subdivided blur geometry.
// Only read UVs used by this pass, independent of the declaration's tail.
template<fo2scene::Overlay pass>
void bindProjectedPost(Draw& d,const MaterialState::PostParameters& parameters) {
    using O=fo2scene::Overlay;
    constexpr unsigned mask=fo2scene::materialInputs(pass).sampled;
    constexpr unsigned sets=mask==15 ? 4 : mask==3 && pass!=O::PostRemap ? 2 : 1;
    static thread_local auto vertex=[] {
        std::string source=R"MSL(#include <metal_stdlib>
using namespace metal;
struct In { float4 p [[attribute(0)]];
)MSL";
        for (unsigned i=0;i<sets;++i)
            source+="float2 uv"+std::to_string(i)+" [[attribute("+std::to_string(i+3)+")]];\n";
        source+=R"MSL(};
struct Out { float4 q [[position]]; float4 a [[user(texcoord0)]]; float4 b [[user(texcoord1)]]; };
vertex Out projectedVS(In v [[stage_in]],constant float* fx [[buffer(30)]]) {
    Out o;
    float w=v.p.w!=0 ? 1.0/v.p.w : 1.0;
    float2 xy=(v.p.xy-float2(fx[16],fx[17])+0.5)/float2(fx[18],fx[19]);
    o.q=float4(xy.x*2-1,1-xy.y*2,v.p.z,1)*w;
    o.a=float4(v.uv0,0,0);
    o.b=float4(0);
)MSL";
        if constexpr (sets>=2) source+="o.a.zw=v.uv1;";
        if constexpr (sets==4) source+="o.b=float4(v.uv2,v.uv3);";
        auto shader=sceneProgram::program(true,"projectedVS",source+"return o; }");
        shader->inputs={{0,unsigned(VertexSemantic::ScreenPosition),0}};
        for (unsigned i=0;i<sets;++i) shader->inputs.push_back({i+3,unsigned(VertexSemantic::TexCoord),i});
        return shader;
    }();
    static thread_local auto fragment=[] {
        std::string source=R"MSL(#include <metal_stdlib>
using namespace metal;
struct In { float4 a [[user(texcoord0)]]; float4 b [[user(texcoord1)]]; };
struct fo2_fragment_Output { float4 oC0 [[color(0)]]; };
fragment fo2_fragment_Output projectedFS(In v [[stage_in]],float4 pos [[position]],
    constant float* fo2fx [[buffer(30)]],constant float4* k [[buffer(0)]])MSL";
        for (unsigned i=0;i<4;++i) if (mask&(1u<<i)) {
            auto n=std::to_string(i);
            source+=",texture2d<float> t"+n+" [[texture("+n+")]],sampler s"+n+" [[sampler("+n+")]]";
        }
        source+=") { fo2_fragment_Output output; float4 a=t0.sample(s0,v.a.xy,bias(fo2fx[32]));";
        if constexpr (pass==O::PostRemap) source+="float4 b=t1.sample(s1,a.ar,bias(fo2fx[33]));";
        else if constexpr (sets>=2) source+="float4 b=t1.sample(s1,v.a.zw,bias(fo2fx[33]));";
        if constexpr (sets==4) source+=R"MSL(
    float4 c=t2.sample(s2,v.b.xy,bias(fo2fx[34]));
    float4 d=t3.sample(s3,v.b.zw,bias(fo2fx[35]));
    a=(a+b+c+d)*0.25;
)MSL";
        if constexpr (pass==O::PostLuma) source+="a.a=dot(a.rgb,k[2].rgb);";
        if constexpr (pass==O::PostRemap) source+="a.rgb+=b.rgb-0.5;";
        if constexpr (pass==O::PostCopy) source+="a*=k[0];";
        if constexpr (pass==O::PostThreshold) source+="a=(a.aaaa-k[0])*k[1]*4;";
        if constexpr (pass==O::PostHighpass) source+="a=(a-k[0])*k[1]*4;";
        if constexpr (pass==O::PostCombine) source+="a=a*k[0]+b*k[1];";
        if constexpr (pass==O::PostMask) source+="a.a=b.a*k[0].a;";
        source+="output.oC0=saturate(a);";
        source+=pixelEffects("output.oC0","pos")+"return output; }";
        return sceneProgram::program(false,"projectedFS",source,mask);
    }();
    d.vs=vertex;
    d.ps=fragment;
    d.attributes={{0,0,0,Element::Float4}};
    for (unsigned i=0;i<sets;++i) d.attributes.push_back({i+3,0,16+8*i,Element::Float2});
    d.vsConstants.clear();
    storeParameters(d.psConstants,parameters);
}
}
