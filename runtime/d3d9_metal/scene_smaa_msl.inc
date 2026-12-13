R"MSL(
#include <metal_stdlib>
using namespace metal;
vertex float4 aaVS(uint id [[vertex_id]]) {
    return float4(id==1 ? 3.f : -1.f,id==2 ? 3.f : -1.f,0,1);
}
// Display-space luma. Store the west and north boundaries once per pixel.
float aaLuma(texture2d<float> scene,int2 p,int2 last) {
    return dot(scene.read(uint2(clamp(p,int2(0),last))).rgb,float3(.2126,.7152,.0722));
}
fragment float2 aaEdges(float4 pos [[position]],texture2d<float> scene [[texture(0)]]) {
    int2 p=int2(pos.xy),last=int2(scene.get_width(),scene.get_height())-1;
    int2 x=int2(1,0),y=int2(0,1);
    float c=aaLuma(scene,p,last);
    float2 prev=float2(aaLuma(scene,p-x,last),aaLuma(scene,p-y,last));
    float2 delta=abs(c-prev);
    float contrast=max(delta.x,delta.y);
    if (contrast<.075f) return 0;
    float2 next=float2(aaLuma(scene,p+x,last),aaLuma(scene,p+y,last));
    float2 outer=float2(aaLuma(scene,p-2*x,last),aaLuma(scene,p-2*y,last));
    float2 local=max(abs(next-c),abs(prev-outer));
    contrast=max(contrast,max(local.x,local.y));
    return step(float2(max(.075f,.5f*contrast)),delta);
}
// Search both ends of a run for crossing edges. A crossing on the
// positive side turns into the current pixel, one on the negative side
// into its neighbour. Stop at T junctions and at the image boundary.
struct AAEnd { int length; float turn; };
AAEnd aaSearch(texture2d<float> edges,int2 p,int axis,int dir,int2 size) {
    int2 across=axis==0 ? int2(1,0) : int2(0,1);
    int2 along=across.yx;
    for (int i=0;i<12;i++) {
        int2 next=p+along*dir;
        if (any(next<0) || any(next>=size)) return {i,0.f};
        int2 q=dir>0 ? next : p;
        float2 a=edges.read(uint2(q)).rg;
        float b=edges.read(uint2(q-across))[1-axis];
        float crossing=a[1-axis]-b;
        float continuation=dir>0 ? a[axis] : edges.read(uint2(next))[axis];
        if (continuation==0) return {i,crossing};
        if (abs(crossing)>.5f) return {i,0.f};
        p=next;
    }
    return {12,0.f};
}
// Analytic SMAA 1x area weights. Integrate the two triangular ramps from
// the ends of the run to its midpoint, clipping each to this pixel.
float2 aaArea(texture2d<float> edges,int2 p,int axis,int2 size) {
    AAEnd a=aaSearch(edges,p,axis,-1,size),b=aaSearch(edges,p,axis,1,size);
    float span=float(a.length+b.length+1);
    float2 h=max(float2(0),span*.5f-float2(a.length,b.length));
    float2 width=min(h,1.f);
    float2 area=width*(h-.5f*width)/span;
    float2 turns=float2(a.turn,b.turn);
    // Soften U shapes less than Z shapes to preserve hard corners.
    if (a.turn*b.turn>0) area*=.55f;
    return float2(dot(area,max(turns,0.f)),dot(area,max(-turns,0.f)));
}
fragment float4 aaWeights(float4 pos [[position]],texture2d<float> edges [[texture(0)]]) {
    int2 p=int2(pos.xy),size=int2(edges.get_width(),edges.get_height());
    float2 e=edges.read(uint2(p)).rg;
    float4 w=0;
    if (e.x>0 && p.x>0) w.xy=aaArea(edges,p,0,size);
    if (e.y>0 && p.y>0) w.zw=aaArea(edges,p,1,size);
    return w;
}
fragment float4 aaBlend(float4 pos [[position]],texture2d<float> scene [[texture(0)]],
                        texture2d<float> weights [[texture(1)]]) {
    uint2 p=uint2(pos.xy),size=uint2(scene.get_width(),scene.get_height());
    uint2 x=uint2(1,0),y=uint2(0,1);
    float4 color=scene.read(p),here=weights.read(p);
    float2 horizontal=float2(here.x,p.x+1<size.x ? weights.read(p+x).y : 0.f);
    float2 vertical=float2(here.z,p.y+1<size.y ? weights.read(p+y).w : 0.f);
    bool side=max(horizontal.x,horizontal.y)>max(vertical.x,vertical.y);
    float2 w=side ? horizontal : vertical;
    float total=w.x+w.y;
    if (total==0) return color;
    uint2 d=side ? x : y;
    // Limit the combined contribution across one-pixel wires.
    w*=min(1.f,.5f/total);
    float3 rgb=color.rgb;
    if (w.x>0) rgb+=w.x*(scene.read(p-d).rgb-color.rgb);
    if (w.y>0) rgb+=w.y*(scene.read(p+d).rgb-color.rgb);
    return float4(rgb,color.a);
}
)MSL"
