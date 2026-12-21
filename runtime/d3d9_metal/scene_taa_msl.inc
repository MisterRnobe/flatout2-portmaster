R"MSL(
#include <metal_stdlib>
using namespace metal;
vertex float4 temporalVS(uint id [[vertex_id]]) {
    return float4(id==1 ? 3.f : -1.f,id==2 ? 3.f : -1.f,0,1);
}
struct TemporalResult {float4 display [[color(0)]]; float4 history [[color(1)]];};
float3 decorrelate(float3 c) {
    return float3(dot(c,float3(.25,.5,.25)),(c.r-c.b)*.5,c.g*.5-(c.r+c.b)*.25);
}
float3 restoreRGB(float3 c) {
    return float3(c.x+c.y-c.z,c.x+c.z,c.x-c.y-c.z);
}
fragment TemporalResult temporalFS(float4 pos [[position]], texture2d<float> current [[texture(0)]],
    texture2d<float> previous [[texture(1)]],texture2d<float> velocity [[texture(2)]],
    depth2d<float> depth [[texture(3)]],constant float4& params [[buffer(0)]]) {
    uint2 pixel=uint2(pos.xy);
    int2 size=int2(current.get_width(),current.get_height());
    float4 color=current.read(pixel);
    float z=depth.read(pixel);
    // Store view distance in history alpha. Zero is reserved for sky.
    float distance=z>=.999999f ? 0.f : min(65000.f,abs(params.y)/max(abs(z-params.x),1e-6f));
    float2 v=velocity.read(pixel).xy;
    float2 oldUV=pos.xy/float2(size)+v;
    if (params.z && all(oldUV>=0) && all(oldUV<=1)) {
        constexpr sampler tap(address::clamp_to_edge,filter::linear);
        float4 old=previous.sample(tap,oldUV,level(0));
        float error=abs(old.a-distance)/max(distance,.01f);
        float trust=1-smoothstep(.03f,.12f,error);
        if (trust>0) {
            // Clip reprojected color to local contrast, including chroma.
            // Reuse the center and clamp the four edges once. Repeating
            // border texels keeps the same nine samples and accumulation order.
            float3 center=decorrelate(color.rgb);
            float3 lo=center,hi=center,mean=0,square=0;
            uint2 lower=uint2(max(int2(pixel)-1,0));
            uint2 upper=min(pixel+1,uint2(size)-1);
            uint xs[]={lower.x,pixel.x,upper.x};
            uint ys[]={lower.y,pixel.y,upper.y};
            #pragma clang loop unroll(full)
            for (int y=0;y<3;y++) {
                #pragma clang loop unroll(full)
                for (int x=0;x<3;x++) {
                    float3 c=(x==1 && y==1) ? center :
                        decorrelate(current.read(uint2(xs[x],ys[y])).rgb);
                    lo=min(lo,c);hi=max(hi,c);
                    mean+=c;square+=c*c;
                }
            }
            mean/=9;
            float3 sigma=sqrt(max(square/9-mean*mean,0.f));
            float3 prior=decorrelate(old.rgb);
            float3 clipped=clamp(prior,max(lo,mean-1.25f*sigma),min(hi,mean+1.25f*sigma));
            float reactive=smoothstep(.04f,.25f,abs(prior.x-clipped.x));
            float speed=length(v*float2(size));
            float weight=mix(.88f,.55f,smoothstep(.5f,18.f,speed))*trust*(1-reactive);
            color.rgb=mix(color.rgb,saturate(restoreRGB(clipped)),weight);
        }
    }
    return {color,float4(color.rgb,distance)};
}
)MSL"
