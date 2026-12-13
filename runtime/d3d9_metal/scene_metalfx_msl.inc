R"MSL(
#include <metal_stdlib>
using namespace metal;
vertex float4 fxVS(uint id [[vertex_id]]) {
    return float4(id==1 ? 3.f : -1.f,id==2 ? 3.f : -1.f,0,1);
}
struct FXSurface { float4 color [[color(0)]]; float z [[depth(any)]]; };
struct FXMasked { float4 color [[color(0)]]; float z [[depth(any)]];
                  float4 material [[color(1)]]; float4 vehicle [[color(2)]]; };
constexpr sampler pointTap(address::clamp_to_edge,filter::nearest);
constexpr sampler linearTap(address::clamp_to_edge,filter::linear);
fragment FXSurface fxSeed(float4 pos [[position]],constant float2& inv [[buffer(0)]],
    texture2d<float> scene [[texture(0)]], depth2d<float> depth [[texture(1)]]) {
    float2 uv=pos.xy*inv;
    float3 c=scene.sample(linearTap,uv).rgb;
    float3 rgb=select(pow((c+.055f)/1.055f,float3(2.4f)),c/12.92f,c<=.04045f);
    return {float4(rgb,.0625f),depth.sample(pointTap,uv)};
}
fragment FXSurface fxRestore(float4 pos [[position]],constant float4& p [[buffer(0)]],
    texture2d<float> scene [[texture(0)]], depth2d<float> depth [[texture(1)]]) {
    float2 uv=pos.xy*p.xy;
    return {float4(scene.sample(linearTap,uv).rgb,1),depth.sample(pointTap,uv+p.zw)};
}
fragment FXMasked fxRestoreMasks(float4 pos [[position]],constant float4& p [[buffer(0)]],
    texture2d<float> scene [[texture(0)]],depth2d<float> depth [[texture(1)]],
    texture2d<float> material [[texture(2)]],texture2d<float> vehicle [[texture(3)]]) {
    float2 uv=pos.xy*p.xy;
    float2 q=uv+p.zw;
    return {float4(scene.sample(linearTap,uv).rgb,1),depth.sample(pointTap,q),
            material.sample(pointTap,q),vehicle.sample(pointTap,q)};
}
)MSL"
