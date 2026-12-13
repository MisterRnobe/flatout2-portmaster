#pragma once
#include "../render/live_trace_scene.h"
#include "../render/reflection_mode.h"
#include "trace_car_shading.h"
#ifndef FO2_NATIVE_ONLY
#include "trace_car_fixture.h"
#endif
#include "trace_prop_shading.h"
#include "primary_trace.h"
namespace fo2render {
inline bool waterTraceEnabled(){return reflectionRTEnabled();}
// Screen radiance is gated by the current opaque depth. The verified car-body
// family can instead evaluate its actual textures at the triangle hit, without
// the primary screen's visibility requirement. Unknown materials keep fallback.
inline const char* waterTraceSource=R"MSL(
#include <metal_raytracing>
using namespace raytracing;
struct CarHit {float4 baryConfidence;uint4 identity;};
bool rtMatchesRaster(float distance,float depth,constant float4* c){
 return distance>0 && depth<.9999999 && abs(distance-c[0].w/(depth-c[0].z))<=.04+.013*distance;
}
kernel void waterTrace(primitive_acceleration_structure scene [[buffer(0)]],
 constant float4* c [[buffer(1)]], device atomic_uint* counts [[buffer(2)]],
 device CarHit* hits [[buffer(3)]],constant float4& traceSettings [[buffer(4)]],
 depth2d<float,access::read> opaque [[texture(0)]],
 texture2d<float> radiance [[texture(1)]], texture2d<float> normals [[texture(2)]],
 depth2d<float,access::read> water [[texture(3)]],
 texture2d<float,access::write> output [[texture(4)]],texture2d<float> primarySurface [[texture(5)]],
 texture2d<float> materials [[texture(6)]],uint2 h [[thread_position_in_grid]]){
 uint2 outSize=uint2(output.get_width(),output.get_height());
 if(any(h>=outSize))return;
 output.write(float4(0),h);
 uint pixel=h.y*outSize.x+h.x;hits[pixel]={float4(0),uint4(0)};
 uint2 size=uint2(opaque.get_width(),opaque.get_height());
 uint2 p=min(uint2((float2(h)+.5)*float2(size)/float2(outSize)),size-1);
 bool sceneMode=traceSettings.z>.5;
 float4 wave=normals.read(p);float z=water.read(p);
 bool wet=c[3].x>.5&&wave.a>.001&&isfinite(z)&&z<.9999999&&z<=opaque.read(p)+2e-6;
 float3 center,n;float receiver,f0,roughness;
 if(wet){
   atomic_fetch_add_explicit(counts+14,1u,memory_order_relaxed);
   center=debugPosition(p,water,c);n=wave.rgb*2-1;f0=c[3].y;roughness=c[3].z;
   receiver=wave.a*(1-.7*roughness)*(1-smoothstep(100.0,150.0,-center.z));
 }else{
   if(!sceneMode)return;
   float4 surface=primarySurface.read(h);
   if(surface.w<=0)return;
   float2 uv=(float2(p)+.5)/float2(size);
   center=float3(((uv*float2(2,-2)+float2(-1,1))-c[1].zw)*surface.w/c[0].xy,-surface.w);
   n=surface.xyz;
   float4 material=traceSettings.w>.5 && rtMatchesRaster(surface.w,opaque.read(p),c)?materials.read(p):float4(0);
   roughness=material.b>0?material.g:.95;
   if(material.b>0 && (material.a==0 || material.r==0))return;
   f0=material.b>0?saturate(material.r/material.a):.025;
   receiver=(material.b>0?material.a:.25)*(1-.85*roughness);
 }
 atomic_fetch_add_explicit(counts+0,1u,memory_order_relaxed);
 float length2=dot(n,n);
 if(!all(isfinite(center))||!isfinite(length2)||length2<.25)return;
 n*=rsqrt(length2);if(dot(n,center)>0)n=-n;
 if(receiver<.001)return;
 float3 incident=normalize(center),direction=reflect(incident,n);
 float reach=traceSettings.x;
 ray r;r.origin=center+n*.06;r.direction=direction;r.min_distance=.25;r.max_distance=reach;
 intersector<triangle_data> query;
 query.assume_geometry_type(geometry_type::triangle);query.accept_any_intersection(false);
 auto hit=query.intersect(r,scene);
 if(hit.type!=intersection_type::triangle)return;
 atomic_fetch_add_explicit(counts+1,1u,memory_order_relaxed);
 float fresnel=f0+(1-f0)*pow(1-clamp(dot(-incident,n),0.0,1.0),5.0);
 float materialConfidence=receiver*(1-hit.distance/(reach+.75))*fresnel;
 if(!isfinite(materialConfidence)||materialConfidence<=0)return;
 hits[pixel]={float4(hit.triangle_barycentric_coord,materialConfidence,0),uint4(hit.primitive_id+1,0,0,0)};
 float3 q=r.origin+direction*hit.distance;
 if(!all(isfinite(q))){hits[pixel].baryConfidence.z=0;return;}
 if(q.z>=-.1){hits[pixel].identity.y=1;atomic_fetch_add_explicit(counts+2,1u,memory_order_relaxed);return;}
 float2 uv=ssrUV(q,c);
 if(any(uv<=.001)||any(uv>=.999)){hits[pixel].identity.y=1;atomic_fetch_add_explicit(counts+2,1u,memory_order_relaxed);return;}
 float edge=min(min(uv.x,1-uv.x),min(uv.y,1-uv.y));
 float screenWeight=smoothstep(0.0,.08,edge);
 float3 rgb;
 if(wet || traceSettings.y>0){
   // Sample color and visibility from the same four texels. A single depth
   // decision followed by bilinear color can flash the occluder's color.
   float2 at=uv*float2(size)-.5, f=fract(at);int2 first=int2(floor(at));
   float coverage=0;float3 sum=0;
   for(uint y=0;y<2;++y)for(uint x=0;x<2;++x){
     uint2 tap=uint2(clamp(first+int2(x,y),int2(0),int2(size)-1));
     float depth=opaque.read(tap),distance=c[0].w/(depth-c[0].z);
     if(!isfinite(distance)||depth>=.9999999||(c[3].x>.5&&normals.read(tap).a>.001&&water.read(tap)<=depth+2e-6))continue;
     float tolerance=.05+.01*distance;
     float weight=(x?f.x:1-f.x)*(y?f.y:1-f.y)*
         (1-smoothstep(tolerance*.5,tolerance,abs(distance+q.z)));
     coverage+=weight;sum+=weight*radiance.read(tap).rgb;
   }
   if(coverage<=1e-6){hits[pixel].identity.y=2;atomic_fetch_add_explicit(counts+3,1u,memory_order_relaxed);return;}
   rgb=sum/coverage;screenWeight*=saturate(coverage);
 }else{
   uint2 hp=min(uint2(uv*float2(size)),size-1);float depth=opaque.read(hp);
   float distance=c[0].w/(depth-c[0].z);
   if(!isfinite(distance)||depth>=.9999999||abs(distance+q.z)>.05+.01*distance||
     (c[3].x>.5&&normals.read(hp).a>.001&&water.read(hp)<=depth+2e-6)){
     hits[pixel].identity.y=2;atomic_fetch_add_explicit(counts+3,1u,memory_order_relaxed);return;}
   // Dry scene hits are filtered after offscreen material shading as well.
   rgb=ssrRoughRadiance(radiance,opaque,uv,sceneMode&&!wet?0.0:roughness,c);
 }
 // The prop pass blends its own material with the visible part of this hit.
 // Save the screen color on every path that can return partial visibility.
 uint3 bytes=uint3(round(saturate(rgb)*255));
 hits[pixel].identity.z=bytes.x|(bytes.y<<8)|(bytes.z<<16);
 hits[pixel].baryConfidence.w=screenWeight;
 output.write(float4(rgb,materialConfidence*screenWeight),h);
 hits[pixel].identity.w=1u;
 atomic_fetch_add_explicit(counts+4,1u,memory_order_relaxed);
}
// Filter the secondary radiance after the hit shaders have supplied their
// color, including off-camera hits. Keep confidence and silhouette at center.
kernel void filterDryRadiance(texture2d<float> hits [[texture(0)]],texture2d<float> surfaces [[texture(1)]],
 texture2d<float> materials [[texture(2)]],depth2d<float,access::read> opaque [[texture(3)]],
 texture2d<float> waterNormals [[texture(4)]],depth2d<float,access::read> water [[texture(5)]],
 texture2d<float,access::write> result [[texture(6)]],constant float4* c [[buffer(0)]],uint2 h [[thread_position_in_grid]]){
 uint2 grid=uint2(hits.get_width(),hits.get_height());
 if(any(h>=grid))return;
 float4 hit=hits.read(h);
 if(hit.a>0){
   uint2 size=uint2(opaque.get_width(),opaque.get_height());
   uint2 p=uint2((float2(h)+.5)*float2(size)/float2(grid));
   float4 surface=surfaces.read(h),m=materials.read(p);
   float depth=opaque.read(p);
   bool wet=c[3].x>.5 && waterNormals.read(p).a>.001 && water.read(p)<=depth+2e-6;
   if(!wet && m.b>0 && m.r>0 && m.g>.15 && rtMatchesRaster(surface.w,depth,c)){
     float3 sum=hit.rgb*hit.a;float weight=hit.a;
     int radius=1+int(3*m.g*m.g);
     const int2 offsets[4]={int2(-1,0),int2(1,0),int2(0,-1),int2(0,1)};
     for(uint i=0;i<4;++i){
       int2 q=int2(h)+radius*offsets[i];
       if(any(q<0)||any(q>=int2(grid)))continue;
       uint2 t=uint2((float2(q)+.5)*float2(size)/float2(grid));
       float4 s=surfaces.read(uint2(q)),other=materials.read(t);
       float d=opaque.read(t);
       if(other.b!=m.b || other.r==0 || abs(other.g-m.g)>.09 || dot(s.xyz,surface.xyz)<.92 ||
          !rtMatchesRaster(s.w,d,c) || abs(s.w-surface.w)>.06+.025*surface.w ||
          (c[3].x>.5 && waterNormals.read(t).a>.001 && water.read(t)<=d+2e-6))continue;
       float4 tap=hits.read(uint2(q));
       float w=tap.a*smoothstep(.15,.65,m.g);sum+=w*tap.rgb;weight+=w;
     }
     hit.rgb=sum/weight;
   }
 }
 result.write(hit,h);
}
// Trace the air-to-water boundary before sampling the authored pool colors.
// The separate UV displacement lets the final pass retain full-resolution tiles.
kernel void submergedTileTrace(primitive_acceleration_structure scene [[buffer(0)]],constant float4* c [[buffer(1)]],
 device const uchar* labels [[buffer(2)]],device CarHit* hits [[buffer(3)]],device const packed_float3* vertices [[buffer(4)]],
 device const uint* indices [[buffer(5)]],device atomic_uint* counts [[buffer(6)]],constant float4& glaze [[buffer(7)]],
 depth2d<float,access::read> opaque [[texture(0)]],texture2d<float> wave [[texture(1)]],depth2d<float,access::read> water [[texture(2)]],
 texture2d<float,access::write> output [[texture(3)]],texture2d<float,access::write> displacement [[texture(4)]],
 uint2 h [[thread_position_in_grid]]){
 uint2 grid=uint2(output.get_width(),output.get_height());if(any(h>=grid))return;
 displacement.write(float4(0),h);
 uint pixel=h.y*grid.x+h.x;output.write(float4(0),h);hits[pixel]={float4(0),uint4(0)};
 uint2 size=uint2(opaque.get_width(),opaque.get_height()),p=uint2((float2(h)+.5)*float2(size)/float2(grid));
 float z=water.read(p);if(wave.read(p).a<=.001||z>=.9999999||z>opaque.read(p)+2e-6)return;
 float3 surface=debugPosition(p,water,c),incident=normalize(surface),wn=wave.read(p).rgb*2-1;
 if(!all(isfinite(surface))||dot(wn,wn)<.25)return;
 wn=normalize(wn);if(dot(wn,incident)>=0)return; // looking out of the water
 float3 incoming=refract(incident,wn,1.0f/1.333f);
 intersector<triangle_data> query;query.assume_geometry_type(geometry_type::triangle);query.accept_any_intersection(false);
 ray r;r.origin=surface;r.direction=incoming;r.min_distance=.025;r.max_distance=25;
 auto floorHit=query.intersect(r,scene);
 if(floorHit.type!=intersection_type::triangle)return;
 uchar kind=labels[floorHit.primitive_id];if(kind!=1 && kind!=2)return;
 float3 point=surface+incoming*floorHit.distance;
 float2 uv=ssrUV(point,c);
 if(point.z<0 && all(uv>=0) && all(uv<1)){
   uint2 q=uint2(uv*float2(size));float sourceZ=water.read(q);
   if(wave.read(q).a>.001 && sourceZ<.9999999 && sourceZ<=opaque.read(q)+2e-6){
     // Check that the straight camera view used as the color source can
     // actually see this same underwater surface (including the driver).
     float3 sight=normalize(point);
     float entry=c[0].w/(sourceZ-c[0].z)/(-sight.z),lengthInWater=length(point)-entry;
     float tolerance=.025+.002*length(point);
     if(lengthInWater>.025){
       ray source;source.origin=sight*entry;source.direction=sight;source.min_distance=.015;source.max_distance=lengthInWater+tolerance;
       auto visible=query.intersect(source,scene);
       if(visible.type==intersection_type::triangle && labels[visible.primitive_id]==kind && abs(visible.distance-lengthInWater)<=tolerance){
         displacement.write(float4(uv-(float2(p)+.5)/float2(size),0,1),h);
         atomic_fetch_add_explicit(counts+2,1u,memory_order_relaxed);
       }
     }
   }
 }
 if(kind!=1)return;
 atomic_fetch_add_explicit(counts,1u,memory_order_relaxed);
 if(glaze.z==0)return;
 uint t=floorHit.primitive_id*3;float3 a=vertices[indices[t]],b=vertices[indices[t+1]],d=vertices[indices[t+2]];
 float3 n=normalize(cross(b-a,d-a));if(!all(isfinite(n)))return;
 if(dot(n,incoming)>0)n=-n;
 r.origin=point+n*.012;r.direction=reflect(incoming,n);r.min_distance=.01;r.max_distance=16;
 auto person=query.intersect(r,scene);
 if(person.type!=intersection_type::triangle || labels[person.primitive_id]!=2)return;
 atomic_fetch_add_explicit(counts+1,1u,memory_order_relaxed);
 // Match the tile material's game-space gloss in the authored pool image.
 // Water transmission is applied separately by the final compositor.
 float f=mix(glaze.x,1.0f,pow(1-saturate(dot(-incoming,n)),5.0));
 float strength=f*(1-.7*glaze.y)*exp(-.08*(floorHit.distance+person.distance));
 hits[pixel]={float4(person.triangle_barycentric_coord,strength,0),uint4(person.primitive_id+1,0,0,0)};
}
)MSL";
// This correctness path is render-thread-owned and synchronous. It never uses
// the asynchronous diagnostic worker's camera-relative AS or mutable buffers.
class WaterTrace {
 id<MTLDevice> device;id<MTLCommandQueue> queue;id<MTLComputePipelineState> pipeline,propsPipeline,primaryPipeline;
 id<MTLComputePipelineState> roughPipeline,tilePipeline;
 id<MTLTexture> tileOutput,refractionUV;uint32_t refractedSamples=0;bool tileActive=false;uint32_t tilePixels=0,tileDriverHits=0,tileShaded=0;
 id<MTLTexture> primaryColor,primarySurface,roughOutput;uint32_t primaryHits=0,primaryVisible=0;
 TracePropShading props;uint32_t lastPropHits=0;uint64_t propHitsTotal=0,propFrames=0;
 struct FrameSample {
   uint64_t frame=0;
   uint32_t triangles=0,rays=0,hits=0,screen=0,offscreen=0,occluded=0,propBindings=0,propHits=0;
 };
 std::array<FrameSample,32> recentFrames{};
 std::vector<std::array<uint32_t,2>> driverRanges;
 id<MTLBuffer> lastHits;
 id<MTLTexture> output;uint64_t completed=0;uint32_t lastWaterRays=0;bool fixture=false;double totalMs=0,maxMs=0;
 TraceCarShading carShading;bool carsEnabled=true;
 uint32_t lastMaterialHits=0,lastOffscreenMaterialHits=0,lastRayOnlyMaterialHits=0,lastDetachedHits=0,lastNearVisibleHits=0;
 uint64_t materialHitsTotal=0,offscreenHitsTotal=0,rayOnlyHitsTotal=0,rayOnlyFrames=0,detachedHitsTotal=0,nearVisibleHitsTotal=0;
 struct TimingWindow {
   unsigned frames=0;
   double collect=0,prepare=0,encode=0,wait=0,gpu=0,triangles=0;
   std::array<double,120> total{};
 } timing;
public:
 std::array<unsigned,3> saveHitSources(const std::filesystem::path& path){
   std::array<unsigned,3> driver={unsigned(driverRanges.size()),0,0};
   if(!lastHits)return {};
   auto copy=[device newBufferWithLength:lastHits.length options:MTLResourceStorageModeShared];
   traceRequire(copy!=nil,"RT hit inspection allocation failed");
   auto command=[queue commandBuffer];auto blit=[command blitCommandEncoder];
   [blit copyFromBuffer:lastHits sourceOffset:0 toBuffer:copy destinationOffset:0 size:lastHits.length];
   [blit endEncoding];traceWait(command);
   auto words=static_cast<const uint32_t*>(copy.contents);
   std::vector<uint8_t> pixels(output.width*output.height);
   for(size_t i=0;i<pixels.size();++i){
     auto source=words[i*8+7];
     const uint32_t primitivePlusOne=words[i*8+4];
     if(primitivePlusOne)for(const auto& range:driverRanges){
       if(primitivePlusOne>range[0]&&primitivePlusOne<=range[1]){++driver[1];driver[2]+=source==1;break;}
     }
     pixels[i]=source?source:(words[i*8+4]?3:0);
   }
   std::ofstream file(path,std::ios::binary);
   file.exceptions(std::ios::badbit|std::ios::failbit);
   file<<"P5\n"<<output.width<<" "<<output.height<<"\n255\n";
   file.write(reinterpret_cast<const char*>(pixels.data()),pixels.size());
   // Store only at inspection time. Explicit frame IDs expose gaps when the
   // primary scene or water layer was missing between two RT submissions.
   std::ofstream recent(path.parent_path()/"rt-recent-frames.csv");
   recent.exceptions(std::ios::badbit|std::ios::failbit);
   recent<<"frame,triangles,water_rays,geometry_hits,screen_hits,offscreen_hits,occluded_hits,prop_bindings,prop_shaded_hits\n";
   const auto count=std::min<uint64_t>(completed,recentFrames.size());
   for(uint64_t i=completed-count;i<completed;++i){
     const auto& row=recentFrames[i%recentFrames.size()];
     recent<<row.frame<<','<<row.triangles<<','<<row.rays<<','<<row.hits<<','<<row.screen<<','
           <<row.offscreen<<','<<row.occluded<<','<<row.propBindings<<','<<row.propHits<<'\n';
   }
   return driver;
 }
 id<MTLTexture> primaryImage()const{return primaryColor;}
 id<MTLTexture> refractionImage()const{return refractedSamples?refractionUV:nil;}
 uint32_t refractionCount()const{return refractedSamples;}
 id<MTLTexture> submergedImage()const{return tileActive?tileOutput:nil;}
 uint32_t tileReceiverCount()const{return tilePixels;}
 uint32_t tileDriverCount()const{return tileDriverHits;}
 uint32_t tileShadedCount()const{return tileShaded;}
 id<MTLTexture> surfaceImage()const{return primarySurface;}
 uint32_t cameraHitCount()const{return primaryHits;}
 uint32_t cameraVisibleCount()const{return primaryVisible;}
 uint32_t propHitCount()const{return lastPropHits;}
 uint32_t waterRayCount()const{return lastWaterRays;}
 uint32_t secondaryRayCount()const{return completed?recentFrames[(completed-1)%recentFrames.size()].rays:0;}
 uint32_t materialHitCount()const{return lastMaterialHits;}
 uint32_t offscreenMaterialHitCount()const{return lastOffscreenMaterialHits;}
 uint32_t rayOnlyMaterialHitCount()const{return lastRayOnlyMaterialHits;}
 uint32_t detachedMaterialHitCount()const{return lastDetachedHits;}
 uint32_t nearVisibleMaterialHitCount()const{return lastNearVisibleHits;}
 void useCarWorklist(bool enabled){carShading.useWorklist(enabled);}
 WaterTrace(id<MTLDevice> value,bool checking=false,id<MTLCommandQueue> sharedQueue=nil):device(value),fixture(checking),carShading(value){@autoreleasepool{
   traceRequire(device&&device.supportsRaytracing,"Water RT unavailable on this device");
   queue=sharedQueue?sharedQueue:[device newCommandQueue];traceRequire(queue!=nil,"Water RT queue allocation failed");
   auto source=std::string(debugViewSource)+ssrSource+waterTraceSource+primaryTraceSource+propTraceSource;
   auto options=[MTLCompileOptions new];options.languageVersion=MTLLanguageVersion2_4;NSError* error=nil;
   auto library=[device newLibraryWithSource:[NSString stringWithUTF8String:source.c_str()] options:options error:&error];
   if(!library)throw std::runtime_error(std::string("Water RT MSL compile: ")+(error?error.localizedDescription.UTF8String:"unknown"));
   pipeline=[device newComputePipelineStateWithFunction:[library newFunctionWithName:@"waterTrace"] error:&error];
   primaryPipeline=[device newComputePipelineStateWithFunction:[library newFunctionWithName:@"traceCamera"] error:&error];
   roughPipeline=[device newComputePipelineStateWithFunction:[library newFunctionWithName:@"filterDryRadiance"] error:&error];
   tilePipeline=[device newComputePipelineStateWithFunction:[library newFunctionWithName:@"submergedTileTrace"] error:&error];
   traceRequire(tilePipeline!=nil,"Submerged tile pipeline allocation failed");
   traceRequire(roughPipeline!=nil,"RT rough material pipeline allocation failed");
   traceRequire(primaryPipeline!=nil,"Primary RT pipeline allocation failed");
   propsPipeline=[device newComputePipelineStateWithFunction:[library newFunctionWithName:@"shadeWaterProps"] error:&error];
   traceRequire(propsPipeline!=nil,"RT prop pipeline allocation failed");
   traceRequire(pipeline!=nil,"Water RT pipeline allocation failed");
 }}
 id<MTLTexture> render(LiveTraceSnapshot snapshot,uint64_t displayFrame,const float* constants,
     id<MTLTexture> depth,id<MTLTexture> color,id<MTLTexture> normals,id<MTLTexture> water,
     const TraceTextureResolver& texture={},const TraceSamplerResolver& sampler={},bool sceneMode=false,id<MTLTexture> materials=nil){@autoreleasepool{
   auto start=std::chrono::steady_clock::now();
   tileActive=false;refractedSamples=tilePixels=tileDriverHits=tileShaded=0;
   traceRequire(snapshot.frame==displayFrame,"Water RT stale display frame");
   const auto& s=snapshot.scene;
   // Preassembled fixtures need validation. The live merger already validates
   // its output and the synchronous path never compares scene fingerprints.
   if(snapshot.prepared){if(!s.indices.empty())validateTraceScene(s);}
   else finalizeLiveTraceSnapshot(snapshot,false);
   if(s.indices.empty())return nil;
   std::array<float,4> projection;std::copy_n(constants,4,projection.begin());
   traceRequire(traceProjectionMatches(s.projection,projection)&&traceRasterShiftMatches(constants[6],constants[7],uint32_t(depth.width),uint32_t(depth.height)),"Water RT camera mismatch");
   traceRequire(depth&&color&&normals&&water&&depth.width==color.width&&depth.height==color.height&&
     normals.width==depth.width&&normals.height==depth.height&&water.width==depth.width&&water.height==depth.height,"Water RT texture dimensions mismatch");
   traceRequire(!materials||(materials.width==depth.width&&materials.height==depth.height),"RT material texture dimensions mismatch");
   const char* quality=std::getenv("FO2_RT_DIVISOR");
   unsigned divisor=!fixture&&quality&&std::strcmp(quality,"2")==0?2:4;
   NSUInteger w=(depth.width+divisor-1)/divisor,h=(depth.height+divisor-1)/divisor;
   traceRequire(w>0&&h>0&&w<=2048&&h<=2048,"Water RT output exceeds limit");
   // All commands using the previous output completed before its replacement.
   if(!output||output.width!=w||output.height!=h){output=nil;
     auto td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:w height:h mipmapped:NO];
     td.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;td.storageMode=MTLStorageModePrivate;
     output=[device newTextureWithDescriptor:td];traceRequire(output!=nil,"Water RT output allocation failed");}
   if(sceneMode&&(!primaryColor||primaryColor.width!=w||primaryColor.height!=h)){
     auto td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:w height:h mipmapped:NO];
     td.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;td.storageMode=MTLStorageModePrivate;
     primaryColor=[device newTextureWithDescriptor:td];primarySurface=[device newTextureWithDescriptor:td];
     traceRequire(primaryColor&&primarySurface,"Primary RT texture allocation failed");
   }
   size_t vb=s.positions.size()*12,ib=s.indices.size()*4;
   const bool filter=sceneMode && materials!=nil;
   if(filter && (!roughOutput || roughOutput.width!=w || roughOutput.height!=h)){
     auto td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:w height:h mipmapped:NO];
     td.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;td.storageMode=MTLStorageModePrivate;
     roughOutput=[device newTextureWithDescriptor:td];traceRequire(roughOutput!=nil,"RT rough material texture allocation failed");
   }
   auto vertices=[device newBufferWithBytes:s.positions.data() length:vb options:MTLResourceStorageModeShared];
   auto indices=[device newBufferWithBytes:s.indices.data() length:ib options:MTLResourceStorageModeShared];
   traceRequire(vertices&&indices,"Water RT geometry allocation failed");
   auto geometry=[MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
   geometry.vertexBuffer=vertices;geometry.vertexStride=12;geometry.vertexFormat=MTLAttributeFormatFloat3;
   geometry.indexBuffer=indices;geometry.indexType=MTLIndexTypeUInt32;geometry.triangleCount=s.indices.size()/3;geometry.opaque=YES;
   auto pd=[MTLPrimitiveAccelerationStructureDescriptor descriptor];pd.geometryDescriptors=@[geometry];
   auto ps=[device accelerationStructureSizesWithDescriptor:pd];
   constexpr size_t limit=128*1024*1024;
   size_t hitBytes=w*h*32;
   std::vector<TraceCarGPU> cars;
   if(carsEnabled)try{cars=carShading.prepare(snapshot,texture,sampler);}catch(const std::exception& error){
     if(fixture)throw;carsEnabled=false;std::fprintf(stderr,"[FO2 RT CAR] Disabled material path: %s; screen-radiance RT retained\n",error.what());}
   size_t carBytes=0;for(auto& car:cars)carBytes+=car.range.vertices*(64+96);
   unsigned rayOnlyMaterials=0,detachedMaterials=0,nearVisibleMaterials=0;for(auto& car:cars){rayOnlyMaterials+=car.range.material->effects[62]>0;detachedMaterials+=car.range.material->effects[61]>0;nearVisibleMaterials+=car.range.material->effects[60]>0;}
   size_t workBytes=cars.empty()?0:(carShading.worklistEnabled()?traceCarWorklistBytes(s.indices.size()/3,w*h,cars.size()):cars.size()*16+4);
   props.prepare(device,snapshot,texture,sampler);
   id<MTLBuffer> tileLabels=nil,tileCounters=nil;
   if(sceneMode&&snapshot.pool&&constants[12]>.5f&&!snapshot.tileRanges.empty()){
     std::vector<uint8_t> labels(s.indices.size()/3);
     auto mark=[&](const auto& ranges,uint8_t label){
       for(auto r:ranges){traceRequire(r[0]<=r[1]&&r[1]<=labels.size(),"Invalid submerged RT primitive range");
         std::fill(labels.begin()+r[0],labels.begin()+r[1],label);}
     };
     mark(snapshot.tileRanges,1);mark(snapshot.driverRanges,2);
     tileLabels=[device newBufferWithBytes:labels.data() length:labels.size() options:MTLResourceStorageModeShared];
     uint32_t zeros[15]{};tileCounters=[device newBufferWithBytes:zeros length:sizeof zeros options:MTLResourceStorageModeShared];
     NSUInteger tw=(w+1)/2,th=(h+1)/2;
     if(!tileOutput||tileOutput.width!=tw||tileOutput.height!=th){
       auto td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:tw height:th mipmapped:NO];
       td.usage=MTLTextureUsageShaderRead|MTLTextureUsageShaderWrite;td.storageMode=MTLStorageModePrivate;
       tileOutput=[device newTextureWithDescriptor:td];refractionUV=[device newTextureWithDescriptor:td];
     }
     traceRequire(tileLabels&&tileCounters&&tileOutput&&refractionUV,"Submerged tile resources unavailable");
   }
   size_t resident=props.bytes()+vb+ib+hitBytes+carBytes+workBytes*(sceneMode?2:1)+output.allocatedSize+primaryColor.allocatedSize+primarySurface.allocatedSize+roughOutput.allocatedSize+sizeof(uint32_t)*30;
   size_t rangeBytes=snapshot.rayOnlyRanges.size()*sizeof(std::array<uint32_t,2>);
   if(sceneMode)resident+=rangeBytes;
   resident+=tileLabels.length+tileCounters.length+tileOutput.allocatedSize+refractionUV.allocatedSize;
   traceRequire(resident<limit&&ps.accelerationStructureSize<limit-resident&&
      ps.buildScratchBufferSize<limit-resident-ps.accelerationStructureSize,"Water RT BLAS memory budget exceeded");
   auto prepared=std::chrono::steady_clock::now();
   auto command=[queue commandBuffer];
   auto primitive=encodeTraceBuild(device,command,pd);
   auto buildEncoded=std::chrono::steady_clock::now();
   // The merged scene is already in this frame's view space. Trace its BLAS
   // directly: an identity-only TLAS adds no geometry or transform information.
   uint32_t zero[15]{};auto counters=[device newBufferWithBytes:zero length:sizeof zero options:MTLResourceStorageModeShared];
   // Both material passes and the optional F6 readback finish before the next
   // render. Reuse the 32-byte-per-pixel scratch allocation at the same size.
   auto hits=lastHits;
   if(!hits||hits.length!=hitBytes)hits=[device newBufferWithLength:hitBytes options:MTLResourceStorageModePrivate];
   traceRequire(counters&&hits,"Water RT hit/counter allocation failed");
   carShading.encodeVertices(command,cars);
   id<MTLBuffer> cameraCounters=nil;
   if(sceneMode){
     cameraCounters=[device newBufferWithBytes:zero length:sizeof zero options:MTLResourceStorageModeShared];
     auto e=[command computeCommandEncoder];traceRequire(cameraCounters&&e,"Primary RT encoder allocation failed");
     [e setComputePipelineState:primaryPipeline];[e setAccelerationStructure:primitive atBufferIndex:0];
     [e setBytes:constants length:64 atIndex:1];[e setBuffer:cameraCounters offset:0 atIndex:2];[e setBuffer:hits offset:0 atIndex:3];
     [e setBuffer:vertices offset:0 atIndex:4];[e setBuffer:indices offset:0 atIndex:5];
     uint32_t rangeCount=uint32_t(snapshot.rayOnlyRanges.size());
     [e setBytes:&rangeCount length:sizeof rangeCount atIndex:7];
     // Most frames have no off-camera draws. Keep the shader argument bound
     // even then, and avoid constructing a per-triangle mask every frame.
     if(rangeBytes<=4096){
       if(rangeCount)[e setBytes:snapshot.rayOnlyRanges.data() length:rangeBytes atIndex:6];
       else [e setBytes:zero length:2*sizeof(uint32_t) atIndex:6];
     }else{
       auto ranges=[device newBufferWithBytes:snapshot.rayOnlyRanges.data() length:rangeBytes options:MTLResourceStorageModeShared];
       traceRequire(ranges!=nil,"Primary RT geometry ranges allocation failed");
       [e setBuffer:ranges offset:0 atIndex:6];
     }
     [e setTexture:depth atIndex:0];[e setTexture:color atIndex:1];[e setTexture:primaryColor atIndex:2];[e setTexture:primarySurface atIndex:3];
     [e dispatchThreads:MTLSizeMake(w,h,1) threadsPerThreadgroup:MTLSizeMake(std::min(NSUInteger(64),primaryPipeline.maxTotalThreadsPerThreadgroup),1,1)];[e endEncoding];
     props.encode(command,propsPipeline,hits,indices,primaryColor,cameraCounters);
     carShading.encode(command,cars,indices,hits,cameraCounters,primaryColor);
   }
   if(tileLabels){
     auto e=[command computeCommandEncoder];traceRequire(e!=nil,"Submerged tile encoder unavailable");
     [e setComputePipelineState:tilePipeline];[e setAccelerationStructure:primitive atBufferIndex:0];
     [e setBytes:constants length:64 atIndex:1];[e setBuffer:tileLabels offset:0 atIndex:2];[e setBuffer:hits offset:0 atIndex:3];
     [e setBuffer:vertices offset:0 atIndex:4];[e setBuffer:indices offset:0 atIndex:5];[e setBuffer:tileCounters offset:0 atIndex:6];
     auto tile=rtSurfaceMaterial(MaterialCue::PoolTile);
     // Art-directed glaze for reflections seen through the blue pool layer.
     bool shadeDriver=!snapshot.driverRanges.empty()&&props.materials();
     float glaze[]={std::min(1.f,3.f*tile.reflectivity),tile.roughness,float(shadeDriver),0};
     [e setBytes:glaze length:sizeof glaze atIndex:7];
     [e setTexture:depth atIndex:0];[e setTexture:normals atIndex:1];[e setTexture:water atIndex:2];[e setTexture:tileOutput atIndex:3];[e setTexture:refractionUV atIndex:4];
     [e dispatchThreads:MTLSizeMake(tileOutput.width,tileOutput.height,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];[e endEncoding];
     if(shadeDriver)props.encode(command,propsPipeline,hits,indices,tileOutput,tileCounters);
   }
   auto encoder=[command computeCommandEncoder];traceRequire(encoder!=nil,"Water RT encoder allocation failed");
   [encoder setComputePipelineState:pipeline];[encoder setAccelerationStructure:primitive atBufferIndex:0];
   [encoder setBytes:constants length:64 atIndex:1];[encoder setBuffer:counters offset:0 atIndex:2];
   [encoder setBuffer:hits offset:0 atIndex:3];
   float traceSettings[]={snapshot.pool?150.f:60.25f,snapshot.pool?1.f:0.f,float(sceneMode),float(materials!=nil)};
   [encoder setBytes:traceSettings length:sizeof traceSettings atIndex:4];
   [encoder setTexture:depth atIndex:0];[encoder setTexture:color atIndex:1];[encoder setTexture:normals atIndex:2];[encoder setTexture:water atIndex:3];[encoder setTexture:output atIndex:4];
   [encoder setTexture:sceneMode?primarySurface:color atIndex:5];[encoder setTexture:materials?materials:color atIndex:6];
   NSUInteger threads=std::min(NSUInteger(64),pipeline.maxTotalThreadsPerThreadgroup);
   [encoder dispatchThreads:MTLSizeMake(w,h,1) threadsPerThreadgroup:MTLSizeMake(threads,1,1)];[encoder endEncoding];
   auto traceEncoded=std::chrono::steady_clock::now();
   props.encode(command,propsPipeline,hits,indices,output,counters);
   auto work=carShading.encode(command,cars,indices,hits,counters,output);
   if(filter){
     auto e=[command computeCommandEncoder];traceRequire(e!=nil,"RT rough material encoder allocation failed");
     [e setComputePipelineState:roughPipeline];[e setBytes:constants length:64 atIndex:0];
     [e setTexture:output atIndex:0];[e setTexture:primarySurface atIndex:1];[e setTexture:materials atIndex:2];
     [e setTexture:depth atIndex:3];[e setTexture:normals atIndex:4];[e setTexture:water atIndex:5];[e setTexture:roughOutput atIndex:6];
     [e dispatchThreads:MTLSizeMake(w,h,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];[e endEncoding];
   }
   auto shadeEncoded=std::chrono::steady_clock::now();
   traceWait(command);
   if(tileCounters){
     auto tc=static_cast<const uint32_t*>(tileCounters.contents);tilePixels=tc[0];tileDriverHits=tc[1];refractedSamples=tc[2];tileShaded=tc[11];
     tileActive=tileShaded>0;
   }
   auto ready=std::chrono::steady_clock::now();
   carShading.completed(work,cars.size());lastHits=hits;driverRanges=std::move(snapshot.driverRanges);
   if(cameraCounters){
     auto data=static_cast<const uint32_t*>(cameraCounters.contents);primaryHits=data[12];primaryVisible=data[13];
     if(!completed||completed%300==0)std::printf("[FO2 RT SCENE] frame=%llu camera_rays=%zu hits=%u displayed_candidates=%u prop_pixels=%u car_pixels=%u\n",
       (unsigned long long)displayFrame,size_t(w*h),primaryHits,primaryVisible,data[11],data[5]);
   }
   ++completed;auto counts=static_cast<const uint32_t*>(counters.contents);lastWaterRays=counts[14];lastPropHits=counts[11];
   propHitsTotal+=lastPropHits;propFrames+=props.materials()>0;
   recentFrames[(completed-1)%recentFrames.size()]={displayFrame,uint32_t(s.indices.size()/3),
       counts[0],counts[1],counts[4],counts[2],counts[3],uint32_t(props.materials()),lastPropHits};
   traceRequire(counts[4]<=counts[1]&&counts[1]<=counts[0]&&counts[0]<=w*h,"Water RT invalid counters");
   traceRequire(counts[6]<=counts[5]&&counts[5]<=counts[1],"Water RT invalid material counters");
   traceRequire(counts[7]<=counts[6],"Water RT invalid offscreen material counter");lastMaterialHits=counts[5];lastOffscreenMaterialHits=counts[7];
   traceRequire(counts[8]<=counts[5],"Water RT invalid ray-only material counter");lastRayOnlyMaterialHits=counts[8];
   traceRequire(counts[9]<=counts[8],"Water RT invalid detached material counter");lastDetachedHits=counts[9];detachedHitsTotal+=counts[9];
   traceRequire(counts[10]<=counts[5],"Water RT invalid near-visible material counter");lastNearVisibleHits=counts[10];nearVisibleHitsTotal+=counts[10];
   materialHitsTotal+=counts[5];offscreenHitsTotal+=counts[7];rayOnlyHitsTotal+=counts[8];if(snapshot.rayOnlyDraws)++rayOnlyFrames;
   double elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();totalMs+=elapsed;maxMs=std::max(maxMs,elapsed);
   if(!fixture){
     auto ms=[](auto end,auto begin){return std::chrono::duration<double,std::milli>(end-begin).count();};
     timing.total[timing.frames++]=elapsed;
     timing.collect+=snapshot.collectNs/1e6;timing.prepare+=ms(prepared,start);
     timing.encode+=ms(shadeEncoded,prepared);timing.wait+=ms(ready,shadeEncoded);
     timing.gpu+=1000*(command.GPUEndTime-command.GPUStartTime);timing.triangles+=s.indices.size()/3;
     if(timing.frames==timing.total.size()){
       std::sort(timing.total.begin(),timing.total.end());
       double n=timing.frames;
       std::printf("[FO2 RT PERF] through frame=%llu, %u traced frames; mean ms: draw capture %.2f, prepare %.2f, encode %.2f, queue wait %.2f (RT GPU %.2f); RT total p50 %.2f p95 %.2f max %.2f; mean triangles %.0f\n",
         (unsigned long long)displayFrame,timing.frames,timing.collect/n,timing.prepare/n,timing.encode/n,timing.wait/n,timing.gpu/n,
         timing.total[59],timing.total[113],timing.total.back(),timing.triangles/n);
       timing={};
     }
   }
   if(!fixture&&(completed==1||completed%300==0)){
     const char* session=std::getenv("FO2_METAL_SESSION_DIR");if(session&&*session){
       auto directory=std::filesystem::path(session)/"rt-water";std::filesystem::create_directories(directory);
       auto ms=[](auto end,auto begin){return std::chrono::duration<double,std::milli>(end-begin).count();};
       NSDictionary* report=@{@"prepare_cpu_wall_ms":@(ms(prepared,start)),
         @"encode_build_cpu_wall_ms":@(ms(buildEncoded,prepared)),@"encode_trace_cpu_wall_ms":@(ms(traceEncoded,buildEncoded)),
         @"encode_shade_cpu_wall_ms":@(ms(shadeEncoded,traceEncoded)),@"submit_and_wait_wall_ms":@(ms(ready,shadeEncoded)),
         @"camera_rays":@(sceneMode?w*h:0),@"camera_geometry_hits":@(primaryHits),@"camera_visible_candidates":@(primaryVisible),
         @"secondary_rays":@(counts[0]),@"mode":sceneMode?@"camera-and-reflection-rays":@"synchronous-hybrid-car-material",@"status":@"running",@"gpu_executed":@YES,
         @"source_frame":@(snapshot.frame),@"display_frame":@(displayFrame),@"completed_frames":@(completed),
         @"prop_diffuse_hits_total":@(propHitsTotal),@"frames_with_prop_bindings":@(propFrames),@"prop_material_bindings":@(props.materials()),@"prop_diffuse_hits":@(lastPropHits),@"full_scene_coverage":@NO,@"offscreen_radiance_supported":@(!cars.empty()||props.materials()>0),@"car_material_draws":@(cars.size()),
         @"acceleration_structure_mode":@"direct-primitive",@"rt_queue_submissions_per_frame":@1,@"gpu_build_trace_shade_ms":@(1000*(command.GPUEndTime-command.GPUStartTime)),
         @"car_worklist_enabled":@(carShading.worklistEnabled()),@"car_worklist_bytes":@(workBytes),
         @"car_shade_candidate_threads":@(carShading.candidateThreads()),@"car_full_grid_candidate_threads":@(carShading.baselineThreads()),
         @"material_budget_drops":@(snapshot.carMaterialBudgetDrops),@"material_evictions":@(snapshot.carMaterialEvictions),@"material_invalid":@(snapshot.carMaterialInvalid),
         @"near_visible_material_draws":@(nearVisibleMaterials),@"near_visible_material_hits":@(counts[10]),@"near_visible_material_hits_total":@(nearVisibleHitsTotal),
         @"car_material_hits":@(counts[5]),@"car_nonscreen_hits":@(counts[6]),@"car_offscreen_hits":@(counts[7]),@"triangles":@(s.indices.size()/3),@"unknown_draws":@(snapshot.unknown),
         @"ray_only_draws":@(snapshot.rayOnlyDraws),@"ray_only_material_hits":@(counts[8]),
         @"car_material_hits_total":@(materialHitsTotal),@"car_offscreen_hits_total":@(offscreenHitsTotal),
         @"ray_only_material_hits_total":@(rayOnlyHitsTotal),@"frames_with_ray_only_geometry":@(rayOnlyFrames),
         @"ray_only_material_draws":@(rayOnlyMaterials),@"detached_material_draws":@(detachedMaterials),
         @"detached_draws":@(snapshot.detachedDraws),@"detached_material_hits":@(counts[9]),@"detached_material_hits_total":@(detachedHitsTotal),
         @"width":@(w),@"height":@(h),@"water_rays":@(sceneMode?counts[14]:counts[0]),@"geometry_hits":@(counts[1]),@"offscreen_hits":@(counts[2]),
         @"hidden_radiance_hits":@(counts[3]),@"radiance_hits":@(counts[4]),@"prepare_build_trace_wait_ms":@(elapsed),@"mean_prepare_build_trace_wait_ms":@(totalMs/completed),@"max_prepare_build_trace_wait_ms":@(maxMs)};
       NSError* error=nil;auto data=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted error:&error];
       traceRequire(data&&[data writeToFile:[NSString stringWithUTF8String:(directory/"progress.json").c_str()] options:NSDataWritingAtomic error:&error],"Water RT report write failed");
     }
   }
   if(completed==1||completed%300==0)std::printf("[FO2 RT WATER] frame=%llu same-frame, triangles=%zu, %lux%lu rays: secondary=%u hit=%u offscreen=%u hidden=%u radiance=%u; prepare/build/trace/wait %.3f ms (hybrid screen radiance)\n",
      (unsigned long long)displayFrame,s.indices.size()/3,(unsigned long)w,(unsigned long)h,counts[0],counts[1],counts[2],counts[3],counts[4],elapsed);
   if(completed==1||completed%300==0)std::printf("[FO2 RT CAR] frame=%llu materials=%zu shaded=%u non-screen=%u offscreen=%u ray-only-draws=%u ray-only-hits=%u detached-draws=%u detached-hits=%u material-ray-only=%u material-detached=%u material-near=%u near-hits=%u budget-drops=%u evicted=%u enabled=%d\n",(unsigned long long)displayFrame,cars.size(),counts[5],counts[6],counts[7],snapshot.rayOnlyDraws,counts[8],snapshot.detachedDraws,counts[9],rayOnlyMaterials,detachedMaterials,nearVisibleMaterials,counts[10],snapshot.carMaterialBudgetDrops,snapshot.carMaterialEvictions,int(carsEnabled));
   return filter?roughOutput:output;
 }}
};

#ifndef FO2_NATIVE_ONLY
int checkMetalWaterTrace(){@autoreleasepool{
 auto device=MTLCreateSystemDefaultDevice();if(!device||!device.supportsRaytracing){std::puts("[FO2 RT WATER CHECK] unavailable");return 77;}
 auto queue=[device newCommandQueue];traceRequire(queue!=nil,"Water fixture queue missing");
 WaterTrace trace(device,true,queue);
 auto texture=[&](MTLPixelFormat format){auto td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:64 height:64 mipmapped:NO];
   td.usage=MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;td.storageMode=format==MTLPixelFormatDepth32Float?MTLStorageModePrivate:MTLStorageModeShared;
   auto image=[device newTextureWithDescriptor:td];traceRequire(image!=nil,"Water fixture texture missing");return image;};
 auto opaque=texture(MTLPixelFormatDepth32Float),water=texture(MTLPixelFormatDepth32Float);
 auto color=texture(MTLPixelFormatRGBA8Unorm),normals=texture(MTLPixelFormatRGBA8Unorm);
 auto clearDepth=[&](id<MTLTexture> image,double z,bool wait=true){auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
   pass.depthAttachment.texture=image;pass.depthAttachment.loadAction=MTLLoadActionClear;pass.depthAttachment.storeAction=MTLStoreActionStore;pass.depthAttachment.clearDepth=z;
   auto command=[queue commandBuffer];auto encoder=[command renderCommandEncoderWithDescriptor:pass];traceRequire(encoder!=nil,"Water fixture clear encoder missing");[encoder endEncoding];
   if(wait)traceWait(command);else [command commit];};
 LiveTraceSnapshot snapshot;snapshot.frame=42;snapshot.prepared=true;snapshot.scene.projection={1,1,1.01f,-.1f};
 snapshot.scene.positions={{{-100,-100,-4}},{{100,-100,-4}},{{100,100,-4}},{{-100,100,-4}}};
 snapshot.scene.indices={0,1,2,0,2,3};snapshot.scene.meshIds={0,0};
 float c[16]={1,1,1.01f,-.1f,0,0,0,0,32,32,0,1,1,.04f,.1f,3};
 std::vector<uint8_t> pixels(64*64*4),waves(64*64*4);
 for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x){auto i=(y*64+x)*4;
   pixels[i]=pixels[i+3]=255;waves[i]=128;waves[i+1]=255;waves[i+2]=128;waves[i+3]=y>=32?255:0;}
 [color replaceRegion:MTLRegionMake2D(0,0,64,64) mipmapLevel:0 withBytes:pixels.data() bytesPerRow:256];
 auto upload=[&]{[normals replaceRegion:MTLRegionMake2D(0,0,64,64) mipmapLevel:0 withBytes:waves.data() bytesPerRow:256];};upload();
 clearDepth(opaque,c[2]+c[3]/4);clearDepth(water,c[2]+c[3]/2);
 auto read=[&](id<MTLTexture> image){auto buffer=[device newBufferWithLength:256*image.height options:MTLResourceStorageModeShared];traceRequire(buffer!=nil,"Water fixture readback buffer missing");
   auto command=[queue commandBuffer];auto encoder=[command blitCommandEncoder];traceRequire(encoder!=nil,"Water fixture readback encoder missing");
   [encoder copyFromTexture:image sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0) sourceSize:MTLSizeMake(image.width,image.height,1)
     toBuffer:buffer destinationOffset:0 destinationBytesPerRow:256 destinationBytesPerImage:256*image.height];[encoder endEncoding];traceWait(command);
   std::vector<uint16_t> result(image.width*image.height*4);
   for(NSUInteger y=0;y<image.height;++y)std::memcpy(result.data()+y*image.width*4,static_cast<const uint8_t*>(buffer.contents)+y*256,image.width*8);return result;};
 auto render=[&]{return read(trace.render(snapshot,42,c,opaque,color,normals,water));};
 auto image=render();unsigned hits=0;
 for(unsigned y=0;y<16;++y)for(unsigned x=0;x<16;++x){auto i=(y*16+x)*4;
   if(y<8)traceRequire(image[i+3]==0,"Water RT modified non-water pixels");
   if(image[i+3]){++hits;traceRequire(image[i]==0x3c00&&image[i+1]==0&&image[i+2]==0,"Water RT wrong reflected radiance");}}
 traceRequire(hits>20,"Water RT synthetic wall reflection missing");
 // The upper half sees the wall directly. Its opaque gloss mask controls
 // dry secondary rays without changing the lower half's water reflection.
 auto materialMap=texture(MTLPixelFormatRGBA8Unorm);
 auto maskedWall=[&](uint8_t red,uint8_t alpha,MaterialCue cue){
   std::vector<uint8_t> bytes(64*64*4);
   for(size_t i=0;i<bytes.size();i+=4){bytes[i]=red;bytes[i+1]=96;bytes[i+2]=uint8_t(cue);bytes[i+3]=alpha;}
   [materialMap replaceRegion:MTLRegionMake2D(0,0,64,64) mipmapLevel:0 withBytes:bytes.data() bytesPerRow:256];
   auto mixed=read(trace.render(snapshot,42,c,opaque,color,normals,water,{},{},true,materialMap));
   for(unsigned i=8*16*4;i<mixed.size();++i)traceRequire(mixed[i]==image[i],"Dry roughness changed a water pixel");
   return trace.secondaryRayCount()-trace.waterRayCount();
 };
 traceRequire(maskedWall(0,255,MaterialCue::DiffuseLighting)==0 &&
              maskedWall(0,0,MaterialCue::CarPaint)==0 &&
              maskedWall(10,255,MaterialCue::PoolTile)==128,"Dry RT did not honor matte, zero gloss and coated wall masks");
 c[6]=1.f/64;c[7]=-1.f/64;auto biased=render();unsigned biasedHits=0;
 for(size_t i=3;i<biased.size();i+=4)if(biased[i])++biasedHits;
 traceRequire(biasedHits>20,"Water RT rejected D3D9 half-pixel raster bias");
 for(unsigned y=32;y<64;++y)for(unsigned x=0;x<64;++x)waves[(y*64+x)*4+3]=64;upload();
 auto partial=render();unsigned partialHits=0;
 for(size_t i=3;i<partial.size();i+=4)if(partial[i]){++partialHits;traceRequire(biased[i]>partial[i],"Water RT ignored authored partial coverage");}
 traceRequire(partialHits>20,"Water RT rejected low-coverage physical water");

 // The actual triangle, independent double-precision CPU intersection.
 TraceRay ray;ray.originMin={0,-.5f,-2,.25f};ray.directionMax={0,.25f,-1,60.25f};ray.mask={255,0,0,0};
 traceRequire(traceSceneReference(snapshot.scene,ray).valid==1,"Water RT independent wall fixture miss");
 auto empty=[&](const std::vector<uint16_t>& data){for(size_t i=3;i<data.size();i+=4)traceRequire(data[i]==0,"Water RT emitted hidden/range-rejected radiance");};
 clearDepth(opaque,c[2]+c[3]);empty(render()); // Foreground occludes water.
 clearDepth(opaque,c[2]+c[3]/4);
 for(size_t i=3;i<waves.size();i+=4)waves[i]=255;upload();empty(render()); // Reflected wall hidden by water.
 for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x)waves[(y*64+x)*4+3]=y>=32?255:0;upload();
 // An independently colored car material must supply blue radiance despite
 // the red screen, including hits which project beyond the screen edge.
 auto carDraw=traceCarFixtureDraw();
 traceRequire(bool(carDraw.vs),"Water RT car check requires local car shader captures in FO2_SHADER_FIXTURES");
 auto set=[&](Draw& draw,bool vertex,unsigned reg,std::array<float,4> value){size_t at=0;auto shader=vertex?draw.vs:draw.ps;auto& bytes=vertex?draw.vsConstants:draw.psConstants;
   for(auto u:shader->uniforms)if(u.kind==0){if(reg>=u.index&&reg<u.index+u.count){std::memcpy(bytes.data()+at+(reg-u.index)*16,value.data(),16);return;}at+=u.count*16;}
   throw std::runtime_error("Car fixture missing constant");};
 set(carDraw,true,0,{1,0,0,0});set(carDraw,true,1,{0,1,0,0});set(carDraw,true,2,{0,0,-c[2],c[3]});set(carDraw,true,3,{0,0,-1,0});
 set(carDraw,true,4,{1,0,0,0});set(carDraw,true,5,{0,1,0,0});set(carDraw,true,6,{0,0,1,0});set(carDraw,true,15,{0,0,1,0});
 for(unsigned r:{17,18,19})set(carDraw,true,r,{0,1,0,0});set(carDraw,false,1,{1,1,1,1});
 auto material=std::make_shared<TraceCarMaterial>();material->vs=carDraw.vs;material->ps=carDraw.ps;
 material->vsConstants=carDraw.vsConstants;material->psConstants=carDraw.psConstants;
 material->effects[62]=1;
 material->effects[61]=1;
 for(auto p:snapshot.scene.positions)material->inputs.push_back({p[0],p[1],p[2],1,0,1,0,1,0,0,0,0,.5f,.5f,0,1});
 std::array<id<MTLTexture>,4> carTextures;std::array<id<MTLSamplerState>,4> carSamplers;
 auto sd=[MTLSamplerDescriptor new];sd.minFilter=sd.magFilter=MTLSamplerMinMagFilterNearest;
 for(unsigned i=0;i<4;++i){auto im=std::make_shared<Image>();im->faces=i%2?6:1;im->rgba.resize(im->faces,Bytes{0,0,uint8_t(i%2?0:255),0});
   material->textures[i]=im;material->versions[i]=im->version;
   auto td=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:1 height:1 mipmapped:NO];
   td.textureType=i%2?MTLTextureTypeCube:MTLTextureType2D;td.storageMode=MTLStorageModeShared;td.usage=MTLTextureUsageShaderRead;
   carTextures[i]=[device newTextureWithDescriptor:td];carSamplers[i]=[device newSamplerStateWithDescriptor:sd];traceRequire(carTextures[i]&&carSamplers[i],"Car fixture texture allocation");
   for(unsigned f=0;f<im->faces;++f)[carTextures[i] replaceRegion:MTLRegionMake2D(0,0,1,1) mipmapLevel:0 slice:f withBytes:im->rgba[f].data() bytesPerRow:4 bytesPerImage:4];
 }
 TraceTextureResolver resolve=[&](const std::shared_ptr<Image>& im,bool){for(unsigned i=0;i<4;++i)if(material->textures[i]==im)return carTextures[i];return (id<MTLTexture>)nil;};
 TraceSamplerResolver sampler=[&](const Sampler&){return carSamplers[0];};
 snapshot.cars={{material,0,2,0,4}};
 clearDepth(opaque,c[2]+c[3]/3); // Hides reflected wall, but leaves water visible.
 for(unsigned y=0;y<64;++y)for(unsigned x=0;x<64;++x){auto i=(y*64+x)*4;waves[i]=230;waves[i+1]=128;waves[i+2]=204;waves[i+3]=y>=32?255:0;}upload();
 snapshot.cars.clear();
 auto prop=std::make_shared<TracePropMaterial>();
 prop->image=material->textures[0];prop->version=prop->image->version;prop->srgb=false;
 prop->vertices.assign(4,TracePropVertex{.5f,.5f,0x01ffffffu,0});
 snapshot.props={{0,prop}};
 // The camera must see the blue wall on a completely dry frame, even
 // though the raster color is red. A nearer, uncaptured foreground hides it.
 c[12]=0;
 clearDepth(opaque,c[2]+c[3]/4);
 trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler,true);
 auto camera=read(trace.primaryImage());
 traceRequire(trace.cameraHitCount()==256&&trace.cameraVisibleCount()==256,"Primary RT missed dry wall");
 for(size_t i=0;i<camera.size();i+=4)
   traceRequire(!camera[i]&&!camera[i+1]&&camera[i+2]==0x3c00&&camera[i+3]==0x3c00,"Primary RT lost dry wall material");
 // The same mesh must not repaint a screen-space flame over a background
 // with clear depth. Explicit ray-only geometry is still camera-visible.
 clearDepth(opaque,1.f);
 trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler,true);
 traceRequire(trace.cameraHitCount()==256&&!trace.cameraVisibleCount(),"Primary RT repainted the stadium over a raster effect");
 empty(read(trace.primaryImage()));
 snapshot.rayOnlyRanges={{0,2}};
 trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler,true);
 traceRequire(trace.cameraVisibleCount()==256,"Explicit ray-only geometry disappeared on clear depth");
 snapshot.rayOnlyRanges.clear();
 // Raster and camera RT use the same queue in gameplay; no intermediate CPU wait.
 clearDepth(opaque,c[2]+c[3]/3,false);
 trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler,true);
 traceRequire(trace.cameraHitCount()==256&&!trace.cameraVisibleCount(),"Primary RT leaked through foreground");
 empty(read(trace.primaryImage()));
 // The far plane excludes a triangle even when its screen projection covers the grid.
 auto distant=snapshot;for(auto& v:distant.scene.positions)v[2]=-20;
 trace.render(distant,42,c,opaque,color,normals,water,resolve,sampler,true);
 traceRequire(!trace.cameraHitCount(),"Primary RT ignored the far clip plane");
 std::puts("[FO2 RT SCENE CHECK] dry camera hits, textured shading, foreground occlusion and far clip passed");
 c[12]=1;
 auto propResult=read(trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler));
 unsigned propHits=0;
 for(size_t i=0;i<propResult.size();i+=4)if(propResult[i+3]){
   ++propHits;traceRequire(!propResult[i]&&!propResult[i+1]&&propResult[i+2]==0x3c00,"Hidden prop used wrong diffuse texture");
 }
 traceRequire(propHits>20&&trace.propHitCount()==propHits,"Hidden prop material missing");
 // A ray through water hits the tiled floor at z=-4, then reaches the
 // offset driver on the way back. A nearer solid must occlude the water.
 {
   auto pool=snapshot;pool.pool=true;
   auto previousWaves=waves;
   for(size_t i=0;i<waves.size();i+=4){waves[i]=waves[i+1]=128;waves[i+2]=255;}upload();
   pool.scene.positions.insert(pool.scene.positions.end(),{{.54f,-8,-3},{.62f,-8,-3},{.62f,8,-3},{.54f,8,-3}});
   pool.scene.indices.insert(pool.scene.indices.end(),{4,5,6,4,6,7});
   pool.scene.meshIds.insert(pool.scene.meshIds.end(),{1,1});
   pool.tileRanges={{0,2}};pool.driverRanges={{2,4}};pool.props={{4,prop}};
   auto solid=texture(MTLPixelFormatDepth32Float);clearDepth(solid,c[2]+c[3]/4);
   float config[16];std::copy_n(c,16,config);config[6]=config[7]=0;
   auto drawPool=[&]{trace.render(pool,42,config,solid,color,normals,water,resolve,sampler,true);};
   drawPool();
   traceRequire(trace.tileReceiverCount()>0&&trace.tileDriverCount()>0&&trace.tileShadedCount()==trace.tileDriverCount()&&trace.submergedImage(),"Submerged driver reflection missing");
   auto blue=read(trace.submergedImage());unsigned count=0;
   for(size_t i=0;i<blue.size();i+=4)if(blue[i+3]){
     ++count;traceRequire(blue[i]==0&&blue[i+1]==0&&blue[i+2]==0x3c00&&blue[i+3]>=0x2800&&blue[i+3]<0x3c00,"Submerged driver texture or glaze weight incorrect");
   }
   traceRequire(count==trace.tileShadedCount(),"Submerged driver coverage mismatch");
   // Remove the driver entirely. A view through water at z=-2 must
   // still displace the tiled plane at z=-4. Expected signed UV offsets
   // use Snell's law for the fixture normal (1/255,1/255,1), normalized.
   pool.scene.indices.resize(6);pool.scene.meshIds.resize(2);pool.scene.positions.resize(4);
   pool.driverRanges.clear();pool.props.clear();drawPool();
   traceRequire(trace.refractionCount()>0&&trace.refractionImage()&&!trace.submergedImage(),"Pool refraction depended on driver");
   auto offsets=read(trace.refractionImage());size_t probe=4*(4*8+6);
   __fp16 dx,dy;std::memcpy(&dx,&offsets[probe],2);std::memcpy(&dy,&offsets[probe+1],2);
   traceRequire(offsets[probe+3]==0x3c00&&std::abs(float(dx)+.05028f)<.0003f&&std::abs(float(dy)+.01066f)<.0003f,"Incorrect Snell displacement through pool water");
   clearDepth(solid,c[2]+c[3]);drawPool();
   traceRequire(!trace.tileReceiverCount()&&!trace.submergedImage()&&!trace.refractionImage(),"Submerged optics leaked through foreground");
   waves=std::move(previousWaves);upload();
 }
 // Same wall and ray geometry across three frames. Move only the primary
 // depth across the visibility threshold: red screen, partial, blue material.
 auto savedWaves=waves;
 for(size_t i=0;i<waves.size();i+=4){waves[i]=128;waves[i+1]=255;waves[i+2]=148;}
 upload();
 auto wallAt=[&](float visibleDepth){
   clearDepth(opaque,c[2]+c[3]/visibleDepth);
   return read(trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler));
 };
 for(bool isPool:{false,true}){
   snapshot.pool=isPool;
   auto visibleProp=wallAt(4),partialProp=wallAt(3.935f),hiddenProp=wallAt(3);
   unsigned stablePixels=0;
   for(size_t i=0;i<visibleProp.size();i+=4){
     if(visibleProp[i]!=0x3c00||visibleProp[i+2]!=0||!visibleProp[i+3])continue;
     traceRequire(partialProp[i]>0 && partialProp[i]<0x3c00 && partialProp[i+2]>0 && partialProp[i+2]<0x3c00 &&
                  hiddenProp[i]==0 && hiddenProp[i+2]==0x3c00,"RT prop visibility transition lost a color source");
     traceRequire(visibleProp[i+3]==partialProp[i+3]&&visibleProp[i+3]==hiddenProp[i+3],
                  "RT prop changed reflection strength during occlusion");
     ++stablePixels;
   }
   traceRequire(stablePixels>10,"RT prop visibility transition lacked on-screen hits");
 }
 snapshot.pool=false;waves=std::move(savedWaves);upload();
 ++prop->version;
 empty(read(trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler)));
 snapshot.props.clear();snapshot.cars={{material,0,2,0,4}};
 auto shaded=read(trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler));
 unsigned blue=0;for(size_t i=0;i<shaded.size();i+=4)if(shaded[i+3]){++blue;traceRequire(shaded[i]==0&&shaded[i+1]==0&&shaded[i+2]==0x3c00,"RT car color came from screen instead of blue material");}
 traceRequire(blue>20&&trace.materialHitCount()==blue&&trace.offscreenMaterialHitCount()>0,"RT car offscreen material shading missing");
 traceRequire(trace.rayOnlyMaterialHitCount()==blue,"RT car lost ray-only hit provenance");
 traceRequire(trace.detachedMaterialHitCount()==blue,"RT car lost detached-part hit provenance");
 // Compare actual GPU output/counters with the retained full-grid path, then
 // split the mesh across materials to exercise prefix ranges and scatter.
 trace.useCarWorklist(false);
 auto fullGrid=read(trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler));
 traceRequire(fullGrid==shaded&&trace.materialHitCount()==blue,"RT car worklist/full-grid mismatch");
 trace.useCarWorklist(true);snapshot.cars={{material,0,1,0,4},{material,1,1,0,4}};
 auto split=read(trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler));
 traceRequire(split==shaded&&trace.materialHitCount()==blue&&trace.detachedMaterialHitCount()==blue,"RT car worklist split material mismatch");
 auto originalIndices=snapshot.scene.indices,originalIds=snapshot.scene.meshIds;
 snapshot.scene.indices.clear();snapshot.scene.meshIds.clear();snapshot.cars.clear();
 for(uint32_t i=0;i<64;++i){
   auto at=(i%2)*3;snapshot.scene.indices.insert(snapshot.scene.indices.end(),originalIndices.begin()+at,originalIndices.begin()+at+3);
   snapshot.scene.meshIds.push_back(i);snapshot.cars.push_back({material,i,1,0,4});
 }
 auto saturated=read(trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler));
 traceRequire(saturated==shaded&&trace.materialHitCount()==blue,"RT car worklist 64-material mismatch");
 snapshot.scene.indices=std::move(originalIndices);snapshot.scene.meshIds=std::move(originalIds);snapshot.cars={{material,0,2,0,4}};
 material->effects[60]=1;material->effects[61]=material->effects[62]=0;
 auto nearVisible=read(trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler));
 traceRequire(nearVisible==shaded&&trace.nearVisibleMaterialHitCount()==blue,"RT car near-visible material counter mismatch");
 ++material->textures[0]->version;empty(read(trace.render(snapshot,42,c,opaque,color,normals,water,resolve,sampler)));
 traceRequire(trace.materialHitCount()==0,"RT car reused a changed texture version");snapshot.cars.clear();
 for(auto& p:snapshot.scene.positions)p[2]=-100;empty(render()); // Out of finite ray range.
 bool staleRejected=false;try{trace.render(snapshot,43,c,opaque,color,normals,water);}catch(const std::exception&){staleRejected=true;}
 traceRequire(staleRejected,"Water RT accepted stale frame");
 std::puts("[FO2 RT WATER CHECK] passed: reflected wall, independent CPU ray, non-water, foreground/water occlusion, finite range, D3D9 half-pixel bias, stale-frame rejection, continuous pool prop visibility, offscreen textured car material and exact worklist/full-grid/64-material agreement");return 0;
}}
#endif
}
