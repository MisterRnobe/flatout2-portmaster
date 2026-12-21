R"(
// Store relative exposure in stops. Meter the scene before bloom and HUD.
// A fixed sample grid bounds the cost independently of display resolution.
fragment float meterFS(texture2d<float> scene [[texture(0)]],
                       texture2d<float> history [[texture(1)]],
                       constant float2& stepSize [[buffer(0)]]) {
    constexpr sampler tap(address::clamp_to_edge,filter::linear);
    float sum=0;
    for (int y=0;y<9;++y) for (int x=0;x<16;++x) {
        float2 uv=(float2(x,y)+.5f)/float2(16,9);
        float3 rgb=scene.sample(tap,uv,level(0)).rgb;
        sum+=log2(clamp(dot(rgb,float3(.2126,.7152,.0722)),.008f,2.f));
    }
    float target=clamp(.65f*(log2(.14f)-sum/144.f),-.65f,.85f);
    if (stepSize.x>=1) return target;
    float prev=history.read(uint2(0)).r;
    return mix(prev,target,target<prev ? stepSize.x : stepSize.y);
}
fragment float4 highlightsFS(float4 pos [[position]],texture2d<float> scene [[texture(0)]],
                             constant float2& size [[buffer(0)]]) {
    constexpr sampler tap(address::clamp_to_edge,filter::linear);
    float3 sum=0;
    for (int i=0;i<4;i++) {
        float2 uv=(pos.xy+(float2(i%2,i/2)-.5f)*.5f)/size;
        float3 rgb=clamp(scene.sample(tap,uv).rgb,0.f,12.f);
        float peak=max(rgb.r,max(rgb.g,rgb.b));
        float knee=clamp(peak-.55f,0.f,.6f);
        sum+=rgb*(max(peak-.85f,knee*knee/1.2f)/max(peak,.001f));
    }
    return float4(sum*.25f,1);
}
// Bilinear sampling combines adjacent weights of a nine-tap Gaussian.
fragment float4 blurFS(float4 pos [[position]],texture2d<float> src [[texture(0)]],
                       constant float2& axis [[buffer(0)]]) {
    constexpr sampler tap(address::clamp_to_edge,filter::linear);
    float2 size=float2(src.get_width(),src.get_height());
    float2 uv=pos.xy/size,d=axis/size;
    return .227027f*src.sample(tap,uv)
        +.316216f*(src.sample(tap,uv+d*1.384615f)+src.sample(tap,uv-d*1.384615f))
        +.070270f*(src.sample(tap,uv+d*3.230769f)+src.sample(tap,uv-d*3.230769f));
}
)"
