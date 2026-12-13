R"(
// Average exp(-height) along the ray. Cap density below the valley floor.
// The small-slope branch avoids cancellation on nearly horizontal rays.
float airColumn(float start,float end) {
    float lo=min(start,end),hi=max(start,end);
    if (hi<=0) return 1.f;
    float span=hi-lo;
    if (span<.01f) return exp(-max(0.f,.5f*(lo+hi)));
    return (max(-lo,0.f)+exp(-max(lo,0.f))-exp(-hi))/span;
}
float3 aerialPerspective(float3 rgb,float2 uv,float z,constant SkyView& view) {
    float2 ndc=float2(2*uv.x-1,1-2*uv.y);
    float3 delta=z*(view.center.xyz+ndc.x*view.right.xyz+ndc.y*view.up.xyz);
    float distance=length(delta);
    if (distance<=8.f) return rgb;
    float3 ray=delta/distance;
    float column=airColumn(view.air.x,view.air.x+delta.y*view.air.y);
    float path=(distance-8.f)*smoothstep(8.f,32.f,distance);
    float3 extinction=view.air.z*float3(.64f,.96f,1.56f)+view.air.w*column;
    float3 scatter=1-exp(-path*extinction);
    // Henyey-Greenstein forward scattering, with g=0.72 for aerosols.
    float mu=clamp(dot(ray,view.sun.xyz),-1.f,1.f);
    float phase=1.5184f-1.44f*mu;
    float forward=.4816f*rsqrt(phase)/phase;
    float3 sun=min(view.radiance.xyz,float3(3.f))*(.023f*forward*column);
    return mix(rgb,view.horizon.rgb+sun,scatter);
}
)"
