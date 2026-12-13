R"(
SceneOutput scenePaint(V v,constant Lighting& light,texture2d<float> paint,texture2d<float> damage,
                  texturecube<float> environment,texturecube<float> diffuse,texturecube<float> localCube,float visibility) {
    constexpr sampler skin(address::repeat,filter::linear,mip_filter::linear,max_anisotropy(8));
    constexpr sampler cube(filter::linear);
    float4 base=mix(paint.sample(skin,v.uv),damage.sample(skin,v.uv),v.alpha);
    if (light.sunDir.w==0) return {float4(base.rgb,1),float4(0),float4(0)};
    if (light.sunDir.w==2) return {float4(float3(visibility),1),float4(0),float4(0)};
    float3 n=unitVector(v.normal),eye=unitVector(-v.delta);
    float4 reflection=environment.sample(cube,reflect(-eye,n));
    if (light.surface.w>0) {
        float4 local=localCube.sample(cube,reflect(-eye,n));
        // Transparent clear pixels leave the original environment visible.
        reflection.rgb=reflection.rgb*(1-.78f*local.a)+.78f*local.rgb;
    }
    float irradiance=diffuse.sample(cube,n).a;
    float3 ambient=light.surface.z>0 ? hemisphere(n,light) : light.ambient.rgb*(.65f+.35f*saturate(n.y));
    float3 albedo=linearRGB(base.rgb);
    float edge=powr(saturate(1-abs(dot(n,eye))),5.f);
    float coat=base.a*(.025f+.75f*edge);
    float3 indirect=albedo*ambient*(1-coat);
    float3 direct=light.sun.rgb*visibility*(albedo*irradiance*(1-coat)+reflection.a*reflection.a*base.a*.55f);
    return {litSurface(indirect,direct+linearRGB(reflection.rgb)*coat,light),receiver(base.a,.3f,.25f,5),float4(.5f+.5f*unitVector(v.tint),v.uv1.x)};
}
#define BODY_INPUT V v [[stage_in]],constant Lighting& light [[buffer(0)]],texture2d<float> paint [[texture(0)]],texture2d<float> damage [[texture(2)]],texturecube<float> environment [[texture(3)]],texturecube<float> diffuse [[texture(4)]],texturecube<float> localCube [[texture(5)]]
fragment float4 sceneBodyFS(BODY_INPUT) {
    return scenePaint(v,light,paint,damage,environment,diffuse,localCube,1).color;
}
fragment float4 sceneBodyShadowFS(BODY_INPUT,constant Cascades& sun [[buffer(1)]],depth2d<float> shadow [[texture(1)]]) {
    float visibility=sunVisibility(v,sun,shadow);
    if (light.sunDir.w==3) return cascadeDebug(v,sun,visibility);
    return scenePaint(v,light,paint,damage,environment,diffuse,localCube,visibility).color;
}
fragment SceneOutput bodyMaskFS(BODY_INPUT) {
    return scenePaint(v,light,paint,damage,environment,diffuse,localCube,1);
}
fragment SceneOutput bodyShadowMaskFS(BODY_INPUT,constant Cascades& sun [[buffer(1)]],depth2d<float> shadow [[texture(1)]]) {
    return scenePaint(v,light,paint,damage,environment,diffuse,localCube,sunVisibility(v,sun,shadow));
}
#undef BODY_INPUT
fragment float4 trackCubeFS(V v [[stage_in]],constant uint& flags [[buffer(0)]],
    texture2d<float> base [[texture(0)]],texture2d<float> detail [[texture(1)]]) {
    constexpr sampler repeatUV(address::repeat,filter::linear,mip_filter::linear);
    constexpr sampler atlas(address::clamp_to_edge,filter::linear,mip_filter::linear);
    float4 color=(flags&1u) ? base.sample(atlas,v.uv)*detail.sample(repeatUV,v.uv1) : base.sample(repeatUV,v.uv);
    if ((flags&4u) && color.a*v.alpha<=.5f) discard_fragment();
    if (flags&2u) color.rgb*=2*v.tint;
    return float4(color.rgb,1);
}
)"
