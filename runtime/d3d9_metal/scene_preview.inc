// One-shot diagnostic. Uses a private queue so the game's render encoder,
// depth, command buffers and presentation are untouched.
#include "../render/trace_scene.h"
void fo2PreviewScene(const fo2render::TraceScene& scene,const char* path) {
  @autoreleasepool {
    constexpr unsigned w=800,h=450;
    using namespace fo2render;
    auto hit=traceSceneReference(scene,TraceRay{{0,0,0,.1f},{0,0,-1,2000},{255}});
    std::fprintf(stderr,"[FO2 SCENE] center ray hit=%u distance=%.3f\n",hit.valid,hit.distance);
#if FO2_ADVANCED_METAL
    const char* rt=std::getenv("FO2_SCENE_RAYS");
    if (rt && !std::strcmp(rt,"1")) {
        try {
            auto output=fo2fs::path(path).parent_path()/"scene-rays";
            auto result=checkPreparedTraceScene("guest-queues",true,&scene,@{@"source_frame":@60},&output);
            std::fprintf(stderr,"[FO2 SCENE] Metal ray check=%d\n",result);
        } catch (const std::exception& e) {
            std::fprintf(stderr,"[FO2 SCENE] Ray pass failed: %s\n",e.what());
        }
    }
#endif
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    NSError* error=nil;
    const char* source=R"(
#include <metal_stdlib>
using namespace metal;
struct V {float4 p [[position]]; float3 v;};
vertex V vs(uint i [[vertex_id]],device const packed_float3* xyz [[buffer(0)]],constant float4& proj [[buffer(1)]]) {
    float3 v=xyz[i];
    return {float4(v.x*proj.x,v.y*proj.y,-v.z*proj.z+proj.w,-v.z),v};
}
fragment float4 fs(V f [[stage_in]]) {
    float3 n=abs(normalize(cross(dfdx(f.v),dfdy(f.v))));
    return float4((.15+.85*n)*(.3+.7*exp(-abs(f.v.z)*.01)),1);
})";
    auto lib=[device newLibraryWithSource:[NSString stringWithUTF8String:source] options:nil error:&error];
    if (!lib) { NSLog(@"Scene shader: %@",error); return; }
    auto pd=[MTLRenderPipelineDescriptor new];
    pd.vertexFunction=[lib newFunctionWithName:@"vs"];
    pd.fragmentFunction=[lib newFunctionWithName:@"fs"];
    pd.colorAttachments[0].pixelFormat=MTLPixelFormatRGBA8Unorm;
    pd.depthAttachmentPixelFormat=MTLPixelFormatDepth32Float;
    auto pipeline=[device newRenderPipelineStateWithDescriptor:pd error:&error];
    if (!pipeline) { NSLog(@"Scene pipeline: %@",error); return; }
    auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:w height:h mipmapped:NO];
    desc.usage=MTLTextureUsageRenderTarget;
    desc.storageMode=MTLStorageModeShared;
    auto color=[device newTextureWithDescriptor:desc];
    desc.pixelFormat=MTLPixelFormatDepth32Float;
    desc.storageMode=MTLStorageModePrivate;
    auto depth=[device newTextureWithDescriptor:desc];
    auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=color;
    pass.colorAttachments[0].loadAction=MTLLoadActionClear;
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    pass.depthAttachment.texture=depth;
    pass.depthAttachment.loadAction=MTLLoadActionClear;
    pass.depthAttachment.clearDepth=1;
    auto ds=[MTLDepthStencilDescriptor new];
    ds.depthCompareFunction=MTLCompareFunctionLess;
    ds.depthWriteEnabled=YES;
    auto z=[device newDepthStencilStateWithDescriptor:ds];
    auto vb=[device newBufferWithBytes:scene.positions.data() length:scene.positions.size()*12 options:MTLResourceStorageModeShared];
    auto ib=[device newBufferWithBytes:scene.indices.data() length:scene.indices.size()*4 options:MTLResourceStorageModeShared];
    if (!color || !depth || !z || !vb || !ib) throw std::runtime_error("Scene resources");
    auto queue=[device newCommandQueue];
    auto cmd=[queue commandBuffer];
    auto e=[cmd renderCommandEncoderWithDescriptor:pass];
    if (!e) throw std::runtime_error("Scene encoder");
    [e setRenderPipelineState:pipeline];
    [e setDepthStencilState:z];
    [e setVertexBuffer:vb offset:0 atIndex:0];
    [e setVertexBytes:scene.projection.data() length:16 atIndex:1];
    [e drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:scene.indices.size()
        indexType:MTLIndexTypeUInt32 indexBuffer:ib indexBufferOffset:0];
    [e endEncoding];
    [cmd commit];
    [cmd waitUntilCompleted];
    if (cmd.status!=MTLCommandBufferStatusCompleted) { NSLog(@"Scene command: %@",cmd.error); return; }
    std::vector<uint8_t> pixels(w*h*4);
    [color getBytes:pixels.data() bytesPerRow:w*4 fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
    std::ofstream file(path,std::ios::binary);
    writeDiagnosticPPM(file,pixels,w,h);
    file.close();
    if (!file) throw std::runtime_error("Scene image write");
  }
}
