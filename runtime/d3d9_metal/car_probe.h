#pragma once
#include "../render/car_probe.h"
#include "debug_views.h"
#include <cstdint>
#if defined(FO2_IOS) && defined(__OBJC__)
#import <Metal/Metal.h>
#include <algorithm>
#include <stdexcept>
#include <string>
#endif

namespace fo2render {
inline constexpr uint32_t carProbeWidth=192, carProbeHeight=96;
inline constexpr uint32_t probeGridWidth=64, probeGridHeight=36;
inline constexpr uint32_t probeHistory=12, probeInterval=5;

// Reproject a bounded history of opaque scene samples into a depth-tested
// environment map. It contains observed scenery in world space, not a second
// guest view, and leaves unsampled directions to the game's environment map.
inline const char* carProbeSource=R"MSL(
struct ProbeSample { float4 position, radiance; };
kernel void probeCapture(depth2d<float,access::read> depth [[texture(0)]],
                         texture2d<float,access::read> scene [[texture(1)]],
                         texture2d<float,access::read> materials [[texture(2)]],
                         device ProbeSample* samples [[buffer(0)]],
                         device float4* anchor [[buffer(1)]],
                         constant float4* c [[buffer(2)]],
                         constant uint4& grid [[buffer(3)]],
                         uint2 at [[thread_position_in_grid]]){
    uint2 size=uint2(depth.get_width(),depth.get_height());
    if(any(at>=grid.xy))return;
    uint2 p=uint2((float2(at)+.5)*float2(size)/float2(grid.xy));
    uint i=grid.z+at.y*grid.x+at.x;
    float distance=-debugPosition(p,depth,c).z;
    float cue=round(materials.read(p).b*255);
    samples[i].position=float4(0);
    if(isfinite(distance)&&distance>=4&&distance<75&&cue!=1&&cue!=3&&cue!=kCarProbeBodyCue){
        float3 world=c[7].xyz+probeDirection(debugPosition(p,depth,c),c);
        samples[i]={float4(world,1),float4(scene.read(p).rgb,1)};
    }
    if(i==grid.z){
        float3 center=0;float weight=0;
        // The nearest body around the chase camera's target gives a probe
        // position without depending on a specific vehicle or guest car ID.
        for(uint y=0;y<9;++y)for(uint x=0;x<9;++x){
            float2 uv=float2(.34+.04*x,.40+.046*y);
            uint2 q=uint2(uv*float2(size));
            if(round(materials.read(q).b*255)!=kCarProbeBodyCue)continue;
            float3 position=debugPosition(q,depth,c);
            if(!all(isfinite(position))||-position.z<2||-position.z>16)continue;
            float w=1/max(2.0,-position.z);
            center+=position*w;weight+=w;
        }
        if(weight>0)*anchor=float4(c[7].xyz+probeDirection(center/weight,c),1);
        else *anchor=float4(0);
    }
}
struct ProbePoint {
    float4 position [[position]];
    float size [[point_size]];
    float3 radiance;
    float confidence;
};
vertex ProbePoint probeRaster(device const ProbeSample* samples [[buffer(0)]],
                            device const float4* anchor [[buffer(1)]],
                            uint i [[vertex_id]]){
    auto s=samples[i];
    float4 center=*anchor;
    float3 offset=s.position.xyz-center.xyz;
    float distance=length(offset);
    if(s.position.w==0||center.w==0||distance<4||distance>65)return {float4(2,2,2,1),1,float3(0),0};
    float2 uv=probeUV(offset/distance);
    return {float4(uv.x*2-1,1-uv.y*2,distance/65,1),clamp(2.0+distance*.055,2.0,5.0),
            s.radiance.rgb,1-smoothstep(22.0,65.0,distance)};
}
fragment float4 probeRasterColor(ProbePoint in [[stage_in]],float2 point [[point_coord]]){
    float confidence=in.confidence*(1-smoothstep(.33,.5,length(point-.5)));
    if(confidence<.04)discard_fragment();
    return float4(in.radiance*confidence,confidence);
}
)MSL";

#if defined(FO2_IOS) && defined(__OBJC__)
class CarReflectionProbe {
  id<MTLComputePipelineState> capture;
  id<MTLRenderPipelineState> raster;
  id<MTLDepthStencilState> depthTest;
  id<MTLTexture> depthAtlas;
  id<MTLBuffer> samples,anchor;
  uint64_t lastCapture=0;
  unsigned snapshots=0,nextSnapshot=0;
  std::array<float,4> lastCameraOrigin{};
public:
  explicit CarReflectionProbe(id<MTLDevice> device, MTLPixelFormat outputFormat) {
    auto source=std::string(debugViewSource)+carProbeSource;
    NSError* error=nil;
    auto library=[device newLibraryWithSource:[NSString stringWithUTF8String:source.c_str()] options:nil error:&error];
    if(!library)throw std::runtime_error(std::string("car reflection MSL: ")+(error?error.localizedDescription.UTF8String:"unknown"));
    capture=[device newComputePipelineStateWithFunction:[library newFunctionWithName:@"probeCapture"] error:&error];
    auto pipeline=[MTLRenderPipelineDescriptor new];
    pipeline.vertexFunction=[library newFunctionWithName:@"probeRaster"];
    pipeline.fragmentFunction=[library newFunctionWithName:@"probeRasterColor"];
    pipeline.inputPrimitiveTopology=MTLPrimitiveTopologyClassPoint;
    pipeline.colorAttachments[0].pixelFormat=outputFormat;
    pipeline.depthAttachmentPixelFormat=MTLPixelFormatDepth32Float;
    raster=[device newRenderPipelineStateWithDescriptor:pipeline error:&error];
    auto depthDesc=[MTLDepthStencilDescriptor new];
    depthDesc.depthCompareFunction=MTLCompareFunctionLess;
    depthDesc.depthWriteEnabled=YES;
    depthTest=[device newDepthStencilStateWithDescriptor:depthDesc];
    auto target=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
      width:carProbeWidth height:carProbeHeight mipmapped:NO];
    target.storageMode=MTLStorageModePrivate;
    target.usage=MTLTextureUsageRenderTarget;
    depthAtlas=[device newTextureWithDescriptor:target];
    samples=[device newBufferWithLength:probeHistory*probeGridWidth*probeGridHeight*32 options:MTLResourceStorageModePrivate];
    anchor=[device newBufferWithLength:16 options:MTLResourceStorageModePrivate];
    if(!capture||!raster||!depthTest||!depthAtlas||!samples||!anchor)
      throw std::runtime_error(std::string("car reflection resources: ")+(error?error.localizedDescription.UTF8String:"allocation failed"));
  }

  void update(id<MTLCommandBuffer> command,uint64_t frame,const float* constants,
              id<MTLTexture> depth,id<MTLTexture> scene,id<MTLTexture> materials,id<MTLTexture> atlas) {
    float separation=0;
    for(unsigned i=0;i<3;++i){float d=constants[28+i]-lastCameraOrigin[i];separation+=d*d;}
    if(frame-lastCapture>24||separation>30*30){snapshots=nextSnapshot=0;}
    if(snapshots&&frame-lastCapture<probeInterval)return;
    lastCapture=frame;
    for(unsigned i=0;i<3;++i)lastCameraOrigin[i]=constants[28+i];

    auto compute=[command computeCommandEncoder];
    [compute setComputePipelineState:capture];
    [compute setTexture:depth atIndex:0];[compute setTexture:scene atIndex:1];[compute setTexture:materials atIndex:2];
    [compute setBuffer:samples offset:0 atIndex:0];[compute setBuffer:anchor offset:0 atIndex:1];
    [compute setBytes:constants length:32*sizeof(float) atIndex:2];
    uint32_t grid[4]={probeGridWidth,probeGridHeight,nextSnapshot*probeGridWidth*probeGridHeight,0};
    [compute setBytes:grid length:sizeof(grid) atIndex:3];
    [compute dispatchThreads:MTLSizeMake(probeGridWidth,probeGridHeight,1) threadsPerThreadgroup:MTLSizeMake(8,8,1)];
    [compute endEncoding];
    nextSnapshot=(nextSnapshot+1)%probeHistory;
    snapshots=std::min(snapshots+1,probeHistory);

    auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=atlas;
    pass.colorAttachments[0].loadAction=MTLLoadActionClear;
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    pass.colorAttachments[0].clearColor=MTLClearColorMake(0,0,0,0);
    pass.depthAttachment.texture=depthAtlas;
    pass.depthAttachment.loadAction=MTLLoadActionClear;
    pass.depthAttachment.storeAction=MTLStoreActionDontCare;
    pass.depthAttachment.clearDepth=1;
    auto render=[command renderCommandEncoderWithDescriptor:pass];
    [render setRenderPipelineState:raster];
    [render setDepthStencilState:depthTest];
    [render setVertexBuffer:samples offset:0 atIndex:0];[render setVertexBuffer:anchor offset:0 atIndex:1];
    [render drawPrimitives:MTLPrimitiveTypePoint vertexStart:0 vertexCount:snapshots*probeGridWidth*probeGridHeight];
    [render endEncoding];
  }
};
#endif
}
