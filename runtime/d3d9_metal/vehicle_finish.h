#pragma once
#include "../render/commands.h"
#include "../render/shader_capture.h"
namespace fo2render {
// Mirrors the float4-aligned blocks in render/material_parameters.h.
inline constexpr char vehicleParametersMSL[]=R"MSL(
struct VehicleParameters {
    float4 clip[4], world[3], eye;
    float facingBase, transmission;
    float2 reserved;
    float4 ambient[3], highlight, fresnel;
};
struct VehicleLighting { float4 modulation, sunlight; };
)MSL";
inline constexpr char vehicleFinishMSL[]=R"(
#include <metal_stdlib>
using namespace metal;
float3 vehicleFog(float3 color,float inverseW,constant float* fo2fx) {
    if (fo2fx[3]>0) {
        float z=1/max(abs(inverseW),1e-20f);
        float density=z*fo2fx[7];
        int mode=int(fo2fx[4]);
        float f=mode==1 ? exp(-density) : mode==2 ? exp(-density*density) :
            mode==3 ? (fo2fx[6]-z)/max(fo2fx[6]-fo2fx[5],1e-6f) : 1.f;
        color=mix(float3(fo2fx[8],fo2fx[9],fo2fx[10]),color,saturate(f));
    }
    return color;
}
)";
// Both the queued geometry path and the translated vertex fallback use
// the same color and transmission calculation.
inline std::shared_ptr<Shader> makeVehicleGlassShader() {
    auto glassPS=std::make_shared<Shader>();
    glassPS->entry="vehicleGlass";
    glassPS->rtSurface=MaterialCue::Glass;
    glassPS->samplerMask=glassPS->cubeSamplerMask=2;
    glassPS->source=std::string(vehicleFinishMSL)+R"(
#include <metal_stdlib>
using namespace metal;
struct Glass {
    float4 position [[position]];
    float4 direction [[user(texcoord1)]];
    float4 fresnel [[user(color0)]];
    float4 specular [[user(color1)]];
};
struct fo2_fragment_Output { float4 oC0 [[color(0)]]; };
fragment fo2_fragment_Output vehicleGlass(Glass v [[stage_in]],constant float* fo2fx [[buffer(30)]],
        texturecube<float> sky [[texture(1)]],sampler sm [[sampler(1)]]) {
    float4 env=sky.sample(sm,v.direction.xyz,bias(fo2fx[33]));
    float edge=saturate(v.fresnel.w);
    float3 reflected=env.rgb*edge+v.specular.rgb*env.a;
    float3 rgb=mix(saturate(reflected)*float3(.92f,.98f,1),env.rgb,.04f+.12f*edge);
    fo2_fragment_Output output;
    output.oC0=float4(vehicleFog(rgb,v.position.w,fo2fx),saturate((1-edge)*v.specular.a));
    return output;
}
)";
    glassPS->hash=shaderHash(glassPS->source.data(),glassPS->source.size());
    return glassPS;
}
}
