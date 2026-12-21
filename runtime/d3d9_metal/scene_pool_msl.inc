R"MSL(
#include <metal_stdlib>
using namespace metal;
struct In { float4 uv [[user(texcoord0)]]; float3 view [[user(texcoord1)]]; float3 encoded [[user(color0)]]; };
float3 decode(float3 value) {
    float3 v=value*2.0f-1.0f;
    return v*(1.5f-0.5f*saturate(dot(v,v)));
}
struct fo2_fragment_Output { float4 oC0 [[color(0)]]; };
fragment fo2_fragment_Output poolFS(In v [[stage_in]],texture2d<float> a [[texture(0)]],texture2d<float> b [[texture(1)]],
    texturecube<float> bottom [[texture(2)]],texturecube<float> sky [[texture(3)]],
    sampler sa [[sampler(0)]],sampler sb [[sampler(1)]],sampler sc [[sampler(2)]],sampler sd [[sampler(3)]],
    constant float* fo2fx [[buffer(30)]]) {
    float3 wave=(a.sample(sa,v.uv.xy,bias(fo2fx[32])).xyz+b.sample(sb,v.uv.zw,bias(fo2fx[33])).xyz)*0.5f;
    fo2_fragment_Output output;
#ifdef FO2_POOL_NORMAL
    float3 n=decode(wave).xzy;
    float3 viewNormal=float3(dot(float3(fo2fx[48],fo2fx[49],fo2fx[50]),n),
                             dot(float3(fo2fx[51],fo2fx[52],fo2fx[53]),n),
                             dot(float3(fo2fx[54],fo2fx[55],fo2fx[56]),n));
    float len=dot(viewNormal,viewNormal);
    output.oC0=float4((isfinite(len)&&len>1e-12f ? viewNormal*rsqrt(len) : float3(0,1,0))*.5f+.5f,1);
#else
    float weight=saturate(dot(decode(wave),decode(v.encoded)));
    output.oC0=mix(bottom.sample(sc,v.view,bias(fo2fx[34])),sky.sample(sd,v.view*float3(1,-1,1),bias(fo2fx[35])),weight);
#endif
    return output;
}
)MSL"
