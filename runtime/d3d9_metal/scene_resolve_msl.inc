R"(
vertex float4 resolveVS(uint id [[vertex_id]]) {
    return float4(id==1 ? 3.f : -1.f,id==2 ? 3.f : -1.f,0,1);
}
fragment float4 seedFS(float4 pos [[position]],texture2d<float> scene [[texture(0)]]) {
    return float4(linearRGB(scene.read(uint2(pos.xy)).rgb),.0625f);
}
// Reconstruct positive view distance from the guest perspective projection.
float sceneDistance(depth2d<float> depth,uint2 pixel,constant float* p) {
    return abs(p[2])/max(abs(depth.read(pixel)-p[0]/p[1]),1e-6f);
}
)"
#include "scene_indirect_msl.inc"
R"(
)"
#include "scene_post_msl.inc"
R"(
struct SkyView { float4 center,right,up,sun,radiance,air,horizon; };
)"
#include "scene_air_msl.inc"
R"(
// Analytic daylight approximation. Increasing optical path near the horizon
// desaturates Rayleigh blue. Forward aerosol scattering follows the level sun.
float3 daylight(float3 ray,constant SkyView& view,float pixelAngle) {
    float mu=clamp(dot(ray,view.sun.xyz),-1.f,1.f);
    float airMass=rsqrt(ray.y*ray.y+.009f);
    float3 scatter=1-exp(-float3(.080f,.164f,.36f)*airMass);
    float3 sky=scatter*(.72f+.19f*mu*mu);
    float phase=1.f+.76f*.76f-1.52f*mu;
    float mie=.4224f*rsqrt(phase)/phase;
    float disk=1-smoothstep(.00465f-pixelAngle,.00465f+pixelAngle,length(ray-view.sun.xyz));
    float3 direct=min(view.radiance.xyz,float3(3.f))*(.018f*mie+6.f*disk);
    return 1-(1-sky)*exp(-direct);
}
float3 skyColor(float3 c,float2 uv,uint2 pixel,float height,depth2d<float> depth,constant SkyView& view) {
    float brightness=dot(c,float3(.2126,.7152,.0722));
    if (depth.read(pixel)>=.999999f) {
        if (view.sun.w>0) {
            float2 ndc=float2(2*uv.x-1,1-2*uv.y);
            float3 ray=normalize(view.center.xyz+ndc.x*view.right.xyz+ndc.y*view.up.xyz);
            // Preserve dark silhouettes and use the original cloud contrast.
            float mask=smoothstep(-.035f,.055f,ray.y)*smoothstep(.15f,.60f,brightness);
            float pixelAngle=length(view.up.xyz)/height;
            float3 sky=daylight(ray,view,pixelAngle);
            float blue=smoothstep(.12f,.28f,c.b-c.r);
            c=mix(c,sky*(.74f+.26f*brightness),mask*mix(.78f,.94f,blue));
        } else {
            float3 tint=mix(float3(.91,.95,1),float3(.49,.72,1),saturate(1.f-uv.y*1.7f));
            c*=mix(float3(1),tint,smoothstep(.32f,.92f,brightness));
        }
    }
    return c;
}
fragment float4 resolveFS(float4 pos [[position]],texture2d<float> layer [[texture(0)]],
                          depth2d<float> depth [[texture(1)]],texture2d<float> meter [[texture(2)]],
                          texture2d<float> bloom [[texture(3)]],constant float* p [[buffer(0)]],
                          constant SkyView& view [[buffer(1)]]) {
    uint2 pixel=uint2(pos.xy);
    float4 sampleColor=layer.read(pixel);
    if (sampleColor.a==0) discard_fragment();
    float3 rgb=sampleColor.rgb;
    if ((p[5]>0 || p[9]>0) && abs(p[1])>.001f && abs(p[2])>.00001f &&
        abs(p[6])>.001f && abs(p[3])>.001f)
        rgb=localLight(layer,depth,pixel,sampleColor,p);
    rgb=max(rgb,0.f);
    float exposure=p[4];
    if (p[10]>0) {
        float2 uv=pos.xy/float2(layer.get_width(),layer.get_height());
        rgb=skyColor(rgb,uv,pixel,float(layer.get_height()),depth,view);
        if (view.air.z>0 && depth.read(pixel)<.999999f)
            rgb=aerialPerspective(rgb,uv,sceneDistance(depth,pixel,p),view);
        if (p[11]>0) exposure*=exp2(meter.read(uint2(0)).r);
        if (p[12]>0) {
            constexpr sampler tap(address::clamp_to_edge,filter::linear);
            rgb+=.095f*bloom.sample(tap,uv,level(0)).rgb;
        }
        // Cool highlights, preserve neutral midtones and lift deep shadows.
        float y=dot(rgb,float3(.2126,.7152,.0722));
        rgb*=mix(float3(1.025f,1.01f,.99f),float3(.94f,.98f,1.04f),smoothstep(.055f,.62f,y));
        rgb+=.009f*(1-exp(-y*36.f))*(1-smoothstep(.04f,.22f,y));
    }
    rgb*=exposure;
    // Compress by peak intensity to retain hue through the shoulder.
    float peak=max(rgb.r,max(rgb.g,rgb.b));
    if (peak>.38f) {
        float shoulder=p[10]>0 ? .62f : .54f;
        rgb*=(.38f+shoulder*(1-1/(1+(peak-.38f)/shoulder)))/peak;
    }
    return float4(encodeRGB(rgb),1);
}
fragment float4 atmosphereFS(float4 pos [[position]],texture2d<float> scene [[texture(0)]],
                             depth2d<float> depth [[texture(1)]],constant SkyView& view [[buffer(0)]]) {
    uint2 pixel=uint2(pos.xy);
    float4 src=scene.read(pixel);
    float2 uv=pos.xy/float2(scene.get_width(),scene.get_height());
    float3 c=linearRGB(src.rgb);
    float3 luma=float3(.2126,.7152,.0722);
    float brightness=dot(c,luma);
    c=skyColor(c,uv,pixel,float(scene.get_height()),depth,view);
    c*=mix(float3(1),float3(.93,.97,1.04),smoothstep(.04f,.6f,brightness));
    // Small soft glow around highlights, attenuated at the bright source.
    constexpr sampler tap(address::clamp_to_edge,filter::linear);
    float2 radius=float2(float(scene.get_height())/scene.get_width(),1)*.004f;
    float3 glow=0;
    for (int i=0;i<9;i++) {
        if (i==4) continue;
        float2 offset=float2(i%3-1,i/3-1);
        float3 v=scene.sample(tap,uv+radius*offset).rgb;
        glow+=v*v*smoothstep(.78f,1.f,dot(v,luma));
    }
    c+=glow*(.004f*(1-saturate(brightness)));
    return float4(encodeRGB(c),src.a);
}
)"
