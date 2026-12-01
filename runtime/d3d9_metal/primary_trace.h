#pragma once
namespace fo2render {
// Positions in the per-frame acceleration structure are already in camera space.
// Keep the identity and barycentrics so the existing material passes can shade
// a camera intersection exactly as they shade an off-screen reflected one.
inline const char* primaryTraceSource=R"MSL(
kernel void traceCamera(primitive_acceleration_structure scene [[buffer(0)]],
    constant float4* c [[buffer(1)]], device atomic_uint* counts [[buffer(2)]],
    device CarHit* hits [[buffer(3)]],device const packed_float3* vertices [[buffer(4)]],
    device const uint* indices [[buffer(5)]],device const uint2* rayOnlyRanges [[buffer(6)]],
    constant uint& rangeCount [[buffer(7)]],depth2d<float,access::read> depth [[texture(0)]],
    texture2d<float> color [[texture(1)]],texture2d<float,access::write> primary [[texture(2)]],
    texture2d<float,access::write> surface [[texture(3)]],uint2 h [[thread_position_in_grid]]){
    uint2 grid=uint2(primary.get_width(),primary.get_height());
    if(any(h>=grid))return;
    uint pixel=h.y*grid.x+h.x;
    hits[pixel]={float4(0),uint4(0)};
    primary.write(float4(0),h);surface.write(float4(0),h);
    uint2 size=uint2(depth.get_width(),depth.get_height());
    uint2 p=min(uint2((float2(h)+.5)*float2(size)/float2(grid)),size-1);
    float2 ndc=((float2(p)+.5)/float2(size))*float2(2,-2)+float2(-1,1)-c[1].zw;
    ray r;r.origin=float3(0);r.direction=normalize(float3(ndc/c[0].xy,-1));
    float nearZ=-c[0].w/c[0].z;
    float farZ=c[0].z>1?c[0].w/(1-c[0].z):65000.0;
    r.min_distance=nearZ/-r.direction.z;r.max_distance=min(farZ,65000.0)/-r.direction.z;
    intersector<triangle_data> query;query.assume_geometry_type(geometry_type::triangle);
    auto hit=query.intersect(r,scene);
    if(hit.type!=intersection_type::triangle)return;
    atomic_fetch_add_explicit(counts+12,1u,memory_order_relaxed);
    float distance=-hit.distance*r.direction.z;
    float raster=depth.read(p),visible=c[0].w/(raster-c[0].z);
    // Uncaptured foreground (foliage, fences, etc.) still occludes traced meshes.
    float tolerance=.04+.012*distance;
    if(raster<.9999999 && visible+tolerance<distance)return;
    bool matches=raster<.9999999 && abs(visible-distance)<=tolerance;
    // The game has already drawn the stadium, including non-depth-writing
    // geometry behind the flames. Only explicitly ray-only geometry can
    // introduce a primary surface without a corresponding raster depth.
    if(!matches){
        uint lo=0,hi=rangeCount;
        while(lo<hi){
            uint mid=lo+(hi-lo)/2;
            if(rayOnlyRanges[mid].y<=hit.primitive_id)lo=mid+1;else hi=mid;
        }
        if(lo==rangeCount || hit.primitive_id<rayOnlyRanges[lo].x)return;
    }
    uint t=hit.primitive_id*3;
    float3 a=vertices[indices[t]],b=vertices[indices[t+1]],d=vertices[indices[t+2]];
    float3 n=normalize(cross(b-a,d-a));
    if(!all(isfinite(n)))return;
    if(dot(n,r.direction)>0)n=-n;
    surface.write(float4(n,distance),h);
    float3 rgb=matches?color.read(p).rgb:float3(.28+.18*abs(n.y));
    primary.write(float4(rgb,1),h);
    hits[pixel]={float4(hit.triangle_barycentric_coord,1,0),uint4(hit.primitive_id+1,0,0,0)};
    atomic_fetch_add_explicit(counts+13,1u,memory_order_relaxed);
}
)MSL";
}
