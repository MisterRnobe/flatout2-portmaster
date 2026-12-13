R"(
float4 vehicleDiffuse(V v,constant Lighting& light,texture2d<float> baseMap,
                 texturecube<float> diffuse,float visibility,bool opaque) {
    constexpr sampler tile(address::repeat,filter::linear,mip_filter::linear);
    constexpr sampler cube(filter::linear);
    float4 base=baseMap.sample(tile,v.uv);
    // Keep the original greater-than-eight test before writing depth.
    if (!opaque && floor(saturate(base.a)*255.f+.5f)<=8) discard_fragment();
    float3 n=unitVector(v.normal);
    float3 albedo=linearRGB(base.rgb);
    float3 ambient=albedo*hemisphere(n,light);
    float3 direct=albedo*visibility*light.sun.rgb*diffuse.sample(cube,n).a;
    if (opaque) return litSurface(ambient,direct,light);
    return float4(outputRGB(ambient+direct,light),base.a);
}
#define DIFFUSE_ARGS V v [[stage_in]],constant Lighting& light [[buffer(0)]],texture2d<float> baseMap [[texture(0)]],texturecube<float> diffuse [[texture(3)]]
#define DIFFUSE_SHADOW constant Cascades& sun [[buffer(1)]],depth2d<float> shadow [[texture(1)]]
fragment float4 tireFS(DIFFUSE_ARGS) {
    return vehicleDiffuse(v,light,baseMap,diffuse,1,false);
}
fragment float4 tireShadowFS(DIFFUSE_ARGS,DIFFUSE_SHADOW) {
    return vehicleDiffuse(v,light,baseMap,diffuse,sunVisibility(v,sun,shadow),false);
}
fragment SceneOutput tireMaskFS(DIFFUSE_ARGS) {
    return {vehicleDiffuse(v,light,baseMap,diffuse,1,false),float4(0),float4(0)};
}
fragment SceneOutput tireShadowMaskFS(DIFFUSE_ARGS,DIFFUSE_SHADOW) {
    return {vehicleDiffuse(v,light,baseMap,diffuse,sunVisibility(v,sun,shadow),false),float4(0),float4(0)};
}
fragment float4 driverFS(DIFFUSE_ARGS) {
    return vehicleDiffuse(v,light,baseMap,diffuse,1,true);
}
fragment float4 driverShadowFS(DIFFUSE_ARGS,DIFFUSE_SHADOW) {
    return vehicleDiffuse(v,light,baseMap,diffuse,sunVisibility(v,sun,shadow),true);
}
fragment SceneOutput driverMaskFS(DIFFUSE_ARGS) {
    return {vehicleDiffuse(v,light,baseMap,diffuse,1,true),float4(0),float4(0)};
}
fragment SceneOutput driverShadowMaskFS(DIFFUSE_ARGS,DIFFUSE_SHADOW) {
    return {vehicleDiffuse(v,light,baseMap,diffuse,sunVisibility(v,sun,shadow),true),float4(0),float4(0)};
}
#undef DIFFUSE_ARGS
#undef DIFFUSE_SHADOW

// Windshields add the reflected contribution and attenuate the scene behind
// them by transmission. Alpha is transmission, not opacity.
float4 windshield(V v,constant Lighting& light,texturecube<float> environment) {
    constexpr sampler cube(filter::linear);
    float3 eye=unitVector(-v.delta),n=unitVector(v.normal);
    float edge=.25f+.5f*powr(saturate(1-abs(dot(eye,n))),5.f);
    float4 env=environment.sample(cube,reflect(-eye,n));
    float3 reflected=env.rgb*edge+light.sun.rgb*env.a;
    float3 rgb=mix(saturate(reflected)*float3(.92f,.98f,1),env.rgb,.04f+.12f*edge);
    return float4(light.surface.z>0 ? linearRGB(rgb) : rgb,(1-edge)*.75f);
}
#define GLASS_ARGS V v [[stage_in]],constant Lighting& light [[buffer(0)]],texturecube<float> environment [[texture(3)]]
fragment float4 windshieldFS(GLASS_ARGS) {
    return windshield(v,light,environment);
}
fragment SceneOutput windshieldMaskFS(GLASS_ARGS) {
    return {windshield(v,light,environment),receiver(1,.04f,.07f,9),float4(0)};
}
#undef GLASS_ARGS
)"
