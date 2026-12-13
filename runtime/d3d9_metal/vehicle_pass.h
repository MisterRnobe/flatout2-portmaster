#pragma once
#include "vehicle_finish.h"
#include "../scene/vehicle_pass.h"
#include "../render/reflection_mode.h"
#include "scene_program.h"
#include "effects.h"
#include "../render/material_parameters.h"

namespace fo2render {
namespace vehiclePass {
using sceneProgram::program;
using sceneProgram::transform;
inline void glass(Draw& d,const VehicleParameters& material) {
    static thread_local auto vertex=program(true,"glassVS",std::string(transform)+vehicleParametersMSL+R"MSL(
struct In { float3 p [[attribute(0)]]; float3 n [[attribute(1)]]; };
struct Out {
    float4 position [[position]];
    float4 direction [[user(texcoord1)]];
    float4 fresnel [[user(color0)]];
    float4 specular [[user(color1)]];
};
vertex Out glassVS(In v [[stage_in]],constant VehicleParameters& m [[buffer(0)]],constant float* fx [[buffer(30)]]) {
    float4 p=float4(v.p,1);
    float3 world=float3(dot(p,m.world[0]),dot(p,m.world[1]),dot(p,m.world[2]));
    float3 n=float3(dot(v.n,m.world[0].xyz),dot(v.n,m.world[1].xyz),dot(v.n,m.world[2].xyz));
    float3 eye=m.eye.xyz-world;
    eye*=rsqrt(max(dot(eye,eye),1.e-20f));
    float facing=dot(eye,n);
    float f=m.facingBase-abs(facing);
    float f2=f*f;
    float edge=m.fresnel.x+m.fresnel.y*f2*f2*f;
    return {transformPoint(p,m.clip,fx),float4(2*facing*n-eye,0),
            float4(m.highlight.rgb,edge),float4(m.highlight.rgb,m.transmission)};
}
)MSL");
    static thread_local auto fragment=makeVehicleGlassShader();
    d.vs=vertex;
    d.ps=fragment;
    d.attributes={{0,0,0,Element::Float3},{1,0,12,Element::Float3}};
    storeParameters(d.vsConstants,material);
    static const bool ssr=reflectionMode()==ReflectionMode::SSR;
    d.material=classifyMaterial(2,true,false,0,0,0,0,ssr ? MaterialCue::Glass : MaterialCue::EnvironmentCube);
}

// Textured glass uses packed vertex color and a separate, angle-dependent
// weight for the environment map. The original normal is already in world space.
inline void window(Draw& d,const VehicleParameters& material,bool vertexLighting=false) {
    static thread_local auto vertex=program(true,"windowVS",std::string(transform)+vehicleParametersMSL+R"MSL(
struct In { float3 p [[attribute(0)]]; float3 n [[attribute(1)]];
            float4 bgra [[attribute(2)]]; float2 uv [[attribute(3)]]; };
struct Out { float4 q [[position]]; float2 uv [[user(texcoord0)]]; float3 ray [[user(texcoord1)]];
             float4 tint [[user(color0)]]; float3 light [[user(color1)]]; };
vertex Out windowVS(In v [[stage_in]],constant VehicleParameters& m [[buffer(0)]],constant float* fx [[buffer(30)]]) {
    float4 p=float4(v.p,1);
    float3 world=float3(dot(p,m.world[0]),dot(p,m.world[1]),dot(p,m.world[2]));
    float3 eye=m.eye.xyz-world;
    float f=m.facingBase-abs(dot(eye*rsqrt(max(dot(eye,eye),1.e-20f)),v.n));
    float weight=m.fresnel.x+m.fresnel.y*f*f*f*f*f;
    return {transformPoint(p,m.clip,fx),v.uv,reflect(-eye,v.n),float4(v.bgra.zyx,weight),m.highlight.rgb};
}
)MSL");
    static thread_local auto litVertex=program(true,"litWindowVS",std::string(transform)+vehicleParametersMSL+R"MSL(
struct In { float3 p [[attribute(0)]]; float3 n [[attribute(1)]]; float2 uv [[attribute(3)]]; };
struct Out { float4 q [[position]]; float2 uv [[user(texcoord0)]]; float3 ray [[user(texcoord1)]];
             float4 tint [[user(color0)]]; float3 light [[user(color1)]]; };
vertex Out litWindowVS(In v [[stage_in]],constant VehicleParameters& m [[buffer(0)]],constant float* fx [[buffer(30)]]) {
    float4 p=float4(v.p,1);
    float3 world=float3(dot(p,m.world[0]),dot(p,m.world[1]),dot(p,m.world[2]));
    float3 eye=m.eye.xyz-world;
    float3 n=float3(dot(v.n,m.world[0].xyz),dot(v.n,m.world[1].xyz),dot(v.n,m.world[2].xyz));
    float4 basis=float4(n,m.facingBase);
    float3 tint=sqrt(abs(float3(dot(basis,m.ambient[0]),dot(basis,m.ambient[1]),dot(basis,m.ambient[2]))));
    float f=m.facingBase-abs(dot(eye*rsqrt(max(dot(eye,eye),1.e-20f)),n));
    f*=f; f*=f; f*=f;
    return {transformPoint(p,m.clip,fx),v.uv,reflect(-eye,n),float4(tint,m.fresnel.x+m.fresnel.y*f),m.highlight.rgb};
}
)MSL");
    static thread_local auto fragment=[] {
        std::string source=R"MSL(#include <metal_stdlib>
using namespace metal;
struct In { float2 uv [[user(texcoord0)]]; float3 ray [[user(texcoord1)]];
            float4 tint [[user(color0)]]; float3 light [[user(color1)]]; };
struct fo2_fragment_Output { float4 oC0 [[color(0)]]; };
fragment fo2_fragment_Output windowFS(In v [[stage_in]],float4 pos [[position]],
    texture2d<float> base [[texture(0)]],sampler s [[sampler(0)]],
    texturecube<float> cube [[texture(1)]],sampler t [[sampler(1)]],constant float* fo2fx [[buffer(30)]]) {
    float4 a=base.sample(s,v.uv,bias(fo2fx[32]));
    float4 b=cube.sample(t,v.ray,bias(fo2fx[33]));
    float weight=a.a*v.tint.a;
    float highlight=a.a*b.a;
    float3 rgb=mix(saturate(2*a.rgb*v.tint.rgb),b.rgb,weight);
    fo2_fragment_Output output;
    output.oC0=float4(saturate(rgb+v.light*highlight),saturate(weight+highlight));
)MSL";
        source+=pixelEffects("output.oC0","pos")+"return output;\n}\n";
        auto shader=program(false,"windowFS",source,3);
        shader->cubeSamplerMask=2;
        shader->rtSurface=MaterialCue::Window;
        return shader;
    }();
    d.vs=vertexLighting ? litVertex : vertex;
    d.ps=fragment;
    if (vertexLighting) d.attributes={{0,0,0,Element::Float3},{1,0,12,Element::Float3},{3,0,24,Element::Float2}};
    else d.attributes={{0,0,0,Element::Float3},{1,0,12,Element::Float3},
                       {2,0,24,Element::Color},{3,0,28,Element::Float2}};
    storeParameters(d.vsConstants,material);
    static const bool ssr=reflectionMode()==ReflectionMode::SSR;
    d.material=classifyMaterial(2,true,false,0,0,0,0,ssr ? MaterialCue::Window : MaterialCue::EnvironmentCube);
}

inline std::shared_ptr<Shader> maskFragment() {
    static thread_local auto fragment=program(false,"silhouetteFS",R"MSL(
#include <metal_stdlib>
using namespace metal;
fragment float4 silhouetteFS(constant float4& intensity [[buffer(0)]]) {
    return intensity;
}
)MSL");
    return fragment;
}

// The guest clears one mask per vehicle and submits its hull and wheels
// with an orthographic matrix and a per-draw intensity. No depth attachment.
inline void mask(Draw& d,const ShadowMaskParameters& material) {
    static thread_local auto vertex=program(true,"silhouetteVS",std::string(transform)+R"MSL(
struct In { float3 p [[attribute(0)]]; };
vertex float4 silhouetteVS(In v [[stage_in]],constant float4* m [[buffer(0)]],constant float* fx [[buffer(30)]]) {
    return transformPoint(float4(v.p,1),m,fx);
}
)MSL");
    d.vs=vertex;
    d.ps=maskFragment();
    d.attributes={{0,0,0,Element::Float3}};
    storeParameters(d.vsConstants,material.clip);
    storeParameters(d.psConstants,material.intensity);
}

// The blended body pass preserves damage-map alpha for the game's fade.
inline void fadedPaint(Draw& d,const VehicleParameters& material,const LitPixelParameters& light) {
    static thread_local auto vertex=program(true,"fadeVS",std::string(transform)+vehicleParametersMSL+R"MSL(
struct In { float3 p [[attribute(0)]]; float3 n [[attribute(1)]];
            float4 color [[attribute(2)]]; float2 uv [[attribute(3)]]; };
struct Out {
    float4 q [[position]]; float2 uv [[user(texcoord0)]]; float3 ray [[user(texcoord1)]];
    float3 normal [[user(texcoord3)]]; float4 lighting [[user(color0)]]; float4 highlight [[user(color1)]];
};
vertex Out fadeVS(In v [[stage_in]],constant VehicleParameters& m [[buffer(0)]],constant float* fx [[buffer(30)]]) {
    float4 p=float4(v.p,1);
    float3 n=float3(dot(v.n,m.world[0].xyz),dot(v.n,m.world[1].xyz),dot(v.n,m.world[2].xyz));
    float4 basis=float4(n,m.facingBase);
    float3 ambient=sqrt(abs(float3(dot(basis,m.ambient[0]),dot(basis,m.ambient[1]),dot(basis,m.ambient[2]))));
    float3 eye=m.eye.xyz-float3(dot(p,m.world[0]),dot(p,m.world[1]),dot(p,m.world[2]));
    eye*=rsqrt(max(dot(eye,eye),1.e-20f));
    float f=m.facingBase-abs(dot(eye,n));
    float weight=m.fresnel.x+m.fresnel.y*f*f*f*f*f;
    return {transformPoint(p,m.clip,fx),v.uv,reflect(-eye,n),n,float4(ambient,weight),float4(m.highlight.rgb,v.color.a)};
}
)MSL");
    static thread_local auto fragment=[] {
        std::string source=R"MSL(#include <metal_stdlib>
using namespace metal;
)MSL";
        source+=vehicleParametersMSL;
        source+=R"MSL(struct In {
    float2 uv [[user(texcoord0)]]; float3 ray [[user(texcoord1)]];
    float3 normal [[user(texcoord3)]]; float4 lighting [[user(color0)]]; float4 highlight [[user(color1)]];
};
struct fo2_fragment_Output { float4 oC0 [[color(0)]]; };
fragment fo2_fragment_Output fadeFS(In v [[stage_in]],float4 pos [[position]],
    texture2d<float> paint [[texture(0)]],sampler s0 [[sampler(0)]],
    texturecube<float> env [[texture(1)]],sampler s1 [[sampler(1)]],
    texture2d<float> damage [[texture(2)]],sampler s2 [[sampler(2)]],
    texturecube<float> light [[texture(3)]],sampler s3 [[sampler(3)]],
    constant VehicleLighting& lightParams [[buffer(0)]],constant float* fo2fx [[buffer(30)]]) {
    float4 base=mix(paint.sample(s0,v.uv,bias(fo2fx[32])),damage.sample(s2,v.uv,bias(fo2fx[34])),v.highlight.w);
    float4 reflection=env.sample(s1,v.ray,bias(fo2fx[33]));
    float sun=light.sample(s3,v.normal,bias(fo2fx[35])).a;
    float3 lit=saturate(saturate((sun*lightParams.sunlight.rgb+v.lighting.rgb)*.5f*lightParams.modulation.rgb)*lightParams.modulation.a);
    float3 rgb=mix(saturate(2.f*base.rgb*lit),reflection.rgb,saturate(base.a*v.lighting.a));
    fo2_fragment_Output output;
    output.oC0=float4(saturate(rgb+v.highlight.rgb*base.a*reflection.a),base.a);
)MSL";
        source+=pixelEffects("output.oC0","pos")+"return output;\n}\n";
        auto shader=program(false,"fadeFS",source,15);
        shader->cubeSamplerMask=10;
        shader->rtSurface=MaterialCue::CarPaint;
        return shader;
    }();
    d.vs=vertex;
    d.ps=fragment;
    d.attributes={{0,0,0,Element::Float3},{1,0,12,Element::Float3},
                  {2,0,24,Element::Color},{3,0,28,Element::Float2}};
    storeParameters(d.vsConstants,material);
    storeParameters(d.psConstants,light);
    static const bool ssr=reflectionMode()==ReflectionMode::SSR;
    d.material=classifyMaterial(10,true,false,0,0,0,0,ssr ? MaterialCue::CarPaint : MaterialCue::EnvironmentCube);
}

// Both driver programs use the same pose as the ray tracing mesh. The packed
// color stores two row offsets and two weights in BGRA memory order.
inline constexpr char skinMSL[]=R"MSL(
struct DriverParameters {
    float4 clip[4], boneScale, ambient[3];
    float ambientW, reserved0, reserved1, reserved2;
    float4 bones[219];
};
float4 driverRow(constant DriverParameters& m,float4 pair,uint row) {
    uint a=uint(clamp(pair.z,0.f,215.f));
    uint b=uint(clamp(pair.x,0.f,215.f));
    return m.bones[a+row]*pair.y+m.bones[b+row]*pair.w;
}
float4 driverPosition(constant DriverParameters& m,float4 pair,float4 p) {
    return float4(dot(p,driverRow(m,pair,0)),dot(p,driverRow(m,pair,1)),
                  dot(p,driverRow(m,pair,2)),dot(p,driverRow(m,pair,3)));
}
)MSL";

inline void driverMask(Draw& d,const DriverParameters& pose,const std::array<float,4>& intensity) {
    static thread_local auto vertex=program(true,"driverMaskVS",std::string(transform)+skinMSL+R"MSL(
struct In { float3 p [[attribute(0)]]; float4 bgra [[attribute(2)]]; };
vertex float4 driverMaskVS(In v [[stage_in]],constant DriverParameters& m [[buffer(0)]],constant float* fx [[buffer(30)]]) {
    float4 p=driverPosition(m,v.bgra.zyxw*m.boneScale,float4(v.p,1));
    return transformPoint(p,m.clip,fx);
}
)MSL");
    d.vs=vertex;
    d.ps=maskFragment();
    d.attributes={{0,0,0,Element::Float3},{2,0,24,Element::Color}};
    storeParameters(d.vsConstants,pose);
    storeParameters(d.psConstants,intensity);
}

// Each tap has its own UV offset, sampler and LOD bias. Preserve the
// multiplicative blend on the receiver, including the linear HDR variant.
inline void projection(Draw& d,const ShadowProjectionParameters& material,const std::array<float,4>& weight) {
    static thread_local auto vertex=program(true,"projectVS",std::string(transform)+R"MSL(
struct In { float3 p [[attribute(0)]]; float2 uv [[attribute(3)]]; };
struct Out { float4 position [[position]]; float4 a [[user(texcoord0)]]; float4 b [[user(texcoord1)]]; };
struct ShadowProjectionParameters { float4 clip[4], taps[4]; };
vertex Out projectVS(In v [[stage_in]],constant ShadowProjectionParameters& m [[buffer(0)]],constant float* fx [[buffer(30)]]) {
    return {transformPoint(float4(v.p,1),m.clip,fx),
            float4(v.uv+m.taps[0].xy,v.uv+m.taps[1].xy),float4(v.uv+m.taps[2].xy,v.uv+m.taps[3].xy)};
}
)MSL");
    static thread_local auto fragment=program(false,"projectFS",R"MSL(
#include <metal_stdlib>
using namespace metal;
struct In { float4 a [[user(texcoord0)]]; float4 b [[user(texcoord1)]]; };
struct fo2_fragment_Output { float4 oC0 [[color(0)]]; };
fragment fo2_fragment_Output projectFS(In v [[stage_in]],constant float4& weight [[buffer(0)]],
    constant float* fo2fx [[buffer(30)]],
    texture2d<float> t0 [[texture(0)]],sampler s0 [[sampler(0)]],
    texture2d<float> t1 [[texture(1)]],sampler s1 [[sampler(1)]],
    texture2d<float> t2 [[texture(2)]],sampler s2 [[sampler(2)]],
    texture2d<float> t3 [[texture(3)]],sampler s3 [[sampler(3)]]) {
    fo2_fragment_Output output;
    float4 result=weight*t0.sample(s0,v.a.xy,bias(fo2fx[32]));
    result+=weight*t1.sample(s1,v.a.zw,bias(fo2fx[33]));
    result+=weight*t2.sample(s2,v.b.xy,bias(fo2fx[34]));
    result+=weight*t3.sample(s3,v.b.zw,bias(fo2fx[35]));
    output.oC0=saturate(result);
    return output;
}
)MSL",15);
    d.vs=vertex;
    d.ps=fragment;
    d.attributes={{0,0,0,Element::Float3},{3,0,16,Element::Float2}};
    storeParameters(d.vsConstants,material);
    storeParameters(d.psConstants,weight);
}
}
}
