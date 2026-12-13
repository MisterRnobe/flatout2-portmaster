R"(
SceneOutput puddleLight(V v,constant Lighting& light,constant float4x4& camera,depth2d<float> bed,float visibility) {
    float z=bed.read(uint2(v.position.xy));
    if (z<v.position.z || z>=.9999999f) discard_fragment();
    float distance=abs(light.finish.z)/max(abs(z-light.finish.y),1e-6f);
    float thickness=max(0.f,distance-abs(v.view.z))*abs(v.delta.y)/max(abs(v.view.z),.001f);
    float2 x=v.worldPos.xz;
    float t=light.finish.x;
    float fade=1-smoothstep(12.f,48.f,length(v.delta));
    // Three travelling waves in world space. Keep the shoreline stationary.
    float3 phase=float3(dot(x,float2(9,4)),dot(x,float2(-5,14)),dot(x,float2(21,-13)));
    float3 wave=cos(phase+t*float3(3,4,5));
    float2 slope=float2(.012f,.005f)*wave.x+float2(-.004f,.011f)*wave.y+
                 float2(.006f,-.004f)*wave.z;
    float edge=v.alpha+.08f*sin(phase.x)*sin(phase.y)*v.alpha;
    float wet=smoothstep(.01f,.43f,edge),water=smoothstep(.18f,.90f,edge);
    wet*=smoothstep(0.f,.009f,thickness);
    water*=smoothstep(.002f,.033f,thickness);
    if (wet<.005f) discard_fragment();
    float3 n=unitVector(v.normal+float3(slope.x,0,slope.y)*fade);
    float3 eye=unitVector(-v.delta);
    float3 ray=reflect(-eye,n);
    float grazing=powr(1-saturate(dot(n,eye)),5.f);
    float fresnel=.0204f+.9796f*grazing;
    float3 sky=mix(float3(.71f,.79f,.84f),float3(.18f,.37f,.70f),saturate(ray.y));
    sky*=light.ambient.rgb+.44f*light.sun.rgb*visibility;
    float glint=powr(saturate(dot(ray,light.sunDir.xyz)),420.f)*visibility;
    // Premultiplied water over the existing lit road. Wet mud absorbs more
    // light than dry ground, with the strongest darkening along the edge.
    float reflection=fresnel*water;
    float opacity=reflection+(1-reflection)*(.32f*wet+.08f*water);
    float3 rgb=reflection*sky+water*(glint*light.sun.rgb*.9f+light.ambient.rgb*float3(.036f,.029f,.017f));
    float3 viewNormal=transpose(float3x3(camera[0].xyz,camera[1].xyz,camera[2].xyz))*n;
    viewNormal.z=-viewNormal.z;
    return {float4(rgb,opacity),receiver(water,.0204f,.115f,14),float4(viewNormal*.5f+.5f,0)};
}
#define PUDDLE_INPUT V v [[stage_in]],constant Lighting& light [[buffer(0)]],constant float4x4& camera [[buffer(2)]],depth2d<float> bed [[texture(0)]]
#define PUDDLE_SHADOW constant Cascades& sun [[buffer(1)]],depth2d<float> shadow [[texture(1)]]
fragment float4 puddleFS(PUDDLE_INPUT) {
    return puddleLight(v,light,camera,bed,1).color;
}
fragment float4 puddleShadowFS(PUDDLE_INPUT,PUDDLE_SHADOW) {
    return puddleLight(v,light,camera,bed,sunVisibility(v,sun,shadow)).color;
}
fragment SceneOutput puddleMaskFS(PUDDLE_INPUT) {
    return puddleLight(v,light,camera,bed,1);
}
fragment SceneOutput puddleShadowMaskFS(PUDDLE_INPUT,PUDDLE_SHADOW) {
    return puddleLight(v,light,camera,bed,sunVisibility(v,sun,shadow));
}
#undef PUDDLE_INPUT
#undef PUDDLE_SHADOW
)"
