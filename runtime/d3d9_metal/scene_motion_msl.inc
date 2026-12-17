R"(
// Screen UV displacement from the current sample to the previous frame.
// +Y points down. (2,2) denotes missing history, outside the valid UV range.
struct MotionCamera {float4x4 camera,projection;};
struct MotionFrame {MotionCamera current,previous;float4 viewport,jitter;};
float2 historyUV(float4 clip,float2 uv) {
    if (clip.w<=0 || clip.z<0 || clip.z>clip.w) return float2(2);
    float2 prev=.5f+float2(.5f,-.5f)*clip.xy/clip.w;
    return all(prev>=0) && all(prev<=1) ? prev-uv : float2(2);
}
float3x3 rotationOf(float4x4 camera) {
    return float3x3(camera[0].xyz,camera[1].xyz,camera[2].xyz);
}
fragment float2 cameraMotionFS(float4 pos [[position]],depth2d<float> depth [[texture(0)]],
                               constant MotionFrame& frame [[buffer(0)]]) {
    if (!frame.viewport.z) return float2(2);
    float2 uv=(pos.xy-frame.jitter.xy)*frame.viewport.xy;
    float2 ndc=uv*float2(2,-2)+float2(-1,1);
    float4x4 proj=frame.current.projection;
    float2 slope=(ndc-proj[2].xy/proj[2].w)/float2(proj[0].x,proj[1].y);
    float3 ray=rotationOf(frame.current.camera)*float3(slope,1);
    float z=depth.read(uint2(pos.xy));
    float3 delta=ray;
    bool sky=z>=.999999f;
    if (!sky) {
        float distance=abs(proj[3].z)/max(abs(z-proj[2].z/proj[2].w),1e-6f);
        delta=ray*distance+(frame.current.camera[3].xyz-frame.previous.camera[3].xyz);
    }
    float3 view=transpose(rotationOf(frame.previous.camera))*delta;
    view.z*=frame.previous.projection[2].w;
    float4 old=frame.previous.projection*float4(view,sky?0.f:1.f);
    if (sky) old.z=old.w;
    return historyUV(old,uv);
}
struct MotionVertex {float4 position [[position,invariant]];float4 old;};
struct MotionInstance { Params params; float4x4 previous; };
vertex MotionVertex objectMotionVS(uint id [[vertex_id]],uint instance [[instance_id]],device const uint* data [[buffer(0)]],
    constant MotionInstance* poses [[buffer(1)]],device const uint* oldData [[buffer(2)]],
    constant MotionFrame& frame [[buffer(4)]]) {
    constant Params& u=poses[instance].params;
    constant float4x4& oldWorld=poses[instance].previous;
    uint i=(id-u.minimum)*u.stride;
    float3 p=as_type<float3>(uint3(data[i],data[i+1],data[i+2]));
    float3 q=as_type<float3>(uint3(oldData[i],oldData[i+1],oldData[i+2]));
    float3 prev=(oldWorld*float4(q,1)).xyz-frame.previous.camera[3].xyz;
    float3 view=transpose(rotationOf(frame.previous.camera))*prev;
    view.z*=frame.previous.projection[2].w;
    float4 old=frame.previous.projection*float4(view,1);
    return {sceneClip(p,u),u.attributes ? old : float4(0)};
}
fragment float2 objectMotionFS(MotionVertex v [[stage_in]],constant MotionFrame& frame [[buffer(0)]]) {
    return historyUV(v.old,(v.position.xy-frame.jitter.xy)*frame.viewport.xy);
}
fragment float4 showMotionFS(float4 pos [[position]],texture2d<float> velocity [[texture(0)]]) {
    float2 v=velocity.read(uint2(pos.xy)).xy;
    if (v.x>1) return float4(.85f,.05f,.75f,1);
    float2 pixels=v*float2(velocity.get_width(),velocity.get_height());
    return float4(.5f+.5f*pixels/(4.f+abs(pixels)),.5f/(1.f+.25f*length(pixels)),1);
}
)"
