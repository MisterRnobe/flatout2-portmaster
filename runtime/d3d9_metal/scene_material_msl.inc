R"(
struct SceneOutput {float4 color [[color(0)]], material [[color(1)]], vehicle [[color(2)]];};
float4 receiver(float mask,float strength,float roughness,float cue) {
    return float4(strength*mask,mix(.9f,roughness,mask),cue/255.f,mask);
}
#define SURFACE_ARGS V v [[stage_in]],constant Lighting& light [[buffer(0)]],texture2d<float> base [[texture(0)]]
#define SHADOW_ARGS constant Cascades& sun [[buffer(1)]],depth2d<float> shadow [[texture(1)]]
fragment SceneOutput opaqueMaskFS(SURFACE_ARGS) {
    return {shade(v,base,light,1),float4(0),float4(0)};
}
fragment SceneOutput opaqueShadowMaskFS(SURFACE_ARGS,SHADOW_ARGS) {
    return {shade(v,base,light,sunVisibility(v,sun,shadow)),float4(0),float4(0)};
}
SceneOutput terrainMask(V v,constant Lighting& light,texture2d<float> base,texture2d<float> detail,float visibility) {
    constexpr sampler atlas(address::clamp_to_edge,filter::linear,mip_filter::linear);
    constexpr sampler tile(address::repeat,filter::linear,mip_filter::linear);
    float mask=base.sample(atlas,v.uv).a*detail.sample(tile,v.uv1).a;
    float roughness=light.finish.x>0 ? light.finish.x : .4472136f;
    float4 material=dot(v.normal,v.normal)>1e-8f ? receiver(mask,.04f,roughness,4) : float4(0);
    return {terrainColor(v,base,detail,light,visibility),material,float4(0)};
}
fragment SceneOutput terrainMaskFS(SURFACE_ARGS,texture2d<float> detail [[texture(2)]]) {
    return terrainMask(v,light,base,detail,1);
}
fragment SceneOutput terrainShadowMaskFS(SURFACE_ARGS,texture2d<float> detail [[texture(2)]],SHADOW_ARGS) {
    return terrainMask(v,light,base,detail,sunVisibility(v,sun,shadow));
}
#undef SURFACE_ARGS
#undef SHADOW_ARGS
)"
