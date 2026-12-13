R"(
// Signed screen offsets in metres, reconstructed from the guest perspective.
// Z points towards the camera. The center ray includes off-axis projection.
float3 sceneOffset(depth2d<float> depth,uint2 q,float z,float3 ray,float2 stepUV,
                   int2 offset,constant float* params) {
    float depthZ=sceneDistance(depth,q,params);
    return ray*(depthZ-z)+float3(float2(offset)*stepUV*depthZ,0);
}
float3 localLight(texture2d<float> layer,depth2d<float> depth,uint2 pixel,
                  float4 surface,constant float* p) {
    float z=sceneDistance(depth,pixel,p);
    float2 size=float2(depth.get_width(),depth.get_height());
    float scale=.5f*abs(p[3])*size.y/max(z,.01f);
    if (scale<=4.f) return surface.rgb;
    float2 stepUV=float2(2,-2)/(size*float2(p[6],p[3]));
    float2 ndc=(float2(pixel)+.5f)*float2(2,-2)/size+float2(-1,1);
    float3 ray=float3((ndc-float2(p[7],p[8])/p[1])/float2(p[6],p[3]),-1);
    int2 at=int2(pixel),limit=int2(size)-1;
    if (any(at<1) || any(at>=limit)) return surface.rgb;
    // Pick the shorter tangent at depth discontinuities.
    float3 dx,dy;
    for (int i=0;i<2;++i) {
        int2 d=i==0 ? int2(1,0) : int2(0,1);
        float3 a=sceneOffset(depth,uint2(at+d),z,ray,stepUV,d,p);
        float3 b=-sceneOffset(depth,uint2(at-d),z,ray,stepUV,-d,p);
        float3 tangent=abs(a.z)<abs(b.z) ? a : b;
        if (i==0) dx=tangent; else dy=tangent;
    }
    float3 normal=cross(dy,dx);
    normal*=rsqrt(max(dot(normal,normal),1e-20f));
    if (dot(normal,ray)>0) normal=-normal;
    constexpr float2 axes[]={float2(1,0),float2(0,1),float2(.707,.707),float2(.707,-.707)};
    float occlusion=0;
    float3 bounce=0;
    for (int i=0;i<4;i++) {
        int2 stepPx=int2(round(axes[i]*min(scale*(i<2?.13f:.38f),36.f)));
        for(int side=-1;side<=1;side+=2) {
            int2 offset=side*stepPx, q=at+offset;
            if(any(q<0)||any(q>limit)) continue;
            float3 delta=sceneOffset(depth,uint2(q),z,ray,stepUV,offset,p);
            float d2=max(dot(delta,delta),1e-6f);
            float horizon=saturate((dot(delta,normal)-.012f)*rsqrt(d2)-.08f);
            float weight=horizon*(1-smoothstep(.04f,1.44f,d2));
            occlusion+=weight;
            if(p[9]>0 && weight>0) {
                // Transparent pixels belong to a different layer. Bound the
                // contribution of hot highlights and never feed back history.
                float4 source=layer.read(uint2(q));
                if(source.a>0) bounce+=min(source.rgb,1.5f)*weight;
            }
        }
    }
    float fade=smoothstep(4.f,10.f,scale);
    float indirect=saturate((surface.a-.0625f)/.9375f);
    float ao=p[5]*min(.78f,occlusion*.19f)*fade;
    return surface.rgb*(1-ao*indirect)+min(surface.rgb,.8f)*bounce*(.07f*fade);
}
)"
