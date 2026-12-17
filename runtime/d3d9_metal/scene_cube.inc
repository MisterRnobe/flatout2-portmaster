// One shared camera-centered probe. Only retain immutable scene buffers:
// transient upload pages may be recycled before presentation.
struct alignas(16) SceneParams {
    fo2scene::Matrix world,camera,projection;
    uint32_t stride,minimum,uv,attributes;
};
struct CubeDraw {
    SceneParams params;
    UniformSlice vb,ib;
    id<MTLTexture> base,detail;
    uint32_t count;
    bool strip,tree,cutout,bounded;
    fo2scene::Bounds box;
};
std::vector<CubeDraw> cubeDraws;
id<MTLTexture> trackCube=nil,cubeDepth=nil;
id<MTLRenderPipelineState> cubePipeline=nil;
unsigned cubeFace=0,cubeReady=0;
uint64_t cubeUpdates=0,cubeMeshes=0,cubeCulled=0;
bool cubeFailed=false;
bool captureCube() const {
    static const bool enabled=[] {
        auto flag=std::getenv("FO2_SCENE_CUBE");
        return flag && !std::strcmp(flag,"1");
    }();
    return enabled && !cubeFailed && fo2scene::directBodies();
}
bool prepareCube() {
    if (cubeDraws.empty() || !fo2MetalRaceActive()) {
        cubeDraws.clear();
        cubeReady=cubeFace=0;
        return false;
    }
    if (!cubePipeline) {
        auto desc=[MTLRenderPipelineDescriptor new];
        desc.vertexFunction=[nativeLibrary newFunctionWithName:@"nativeVS"];
        desc.fragmentFunction=[nativeLibrary newFunctionWithName:@"trackCubeFS"];
        desc.colorAttachments[0].pixelFormat=MTLPixelFormatRGBA8Unorm;
        desc.depthAttachmentPixelFormat=MTLPixelFormatDepth32Float;
        NSError* error=nil;
        cubePipeline=[device newRenderPipelineStateWithDescriptor:desc error:&error];
        auto image=[MTLTextureDescriptor textureCubeDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                            size:128 mipmapped:NO];
        image.storageMode=MTLStorageModePrivate;
        image.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
        trackCube=[device newTextureWithDescriptor:image];
        trackCube.label=@"Local track reflections";
        auto depth=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                            width:128 height:128 mipmapped:NO];
        depth.storageMode=MTLStorageModePrivate;
        depth.usage=MTLTextureUsageRenderTarget;
        cubeDepth=[device newTextureWithDescriptor:depth];
        if (!cubePipeline || !trackCube || !cubeDepth) {
            NSLog(@"Track cube unavailable: %@",error);
            cubeFailed=true;
            cubeDraws.clear();
            return false;
        }
    }
    return true;
}
void encodeCubeFace() {
    endPass();
    begin();
    auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=trackCube;
    pass.colorAttachments[0].slice=cubeFace;
    pass.colorAttachments[0].loadAction=MTLLoadActionClear;
    pass.colorAttachments[0].clearColor=MTLClearColorMake(0,0,0,0);
    pass.colorAttachments[0].storeAction=MTLStoreActionStore;
    pass.depthAttachment.texture=cubeDepth;
    pass.depthAttachment.loadAction=MTLLoadActionClear;
    pass.depthAttachment.clearDepth=1;
    pass.depthAttachment.storeAction=MTLStoreActionDontCare;
    inventory.history(trackCube);
    if (inventory.enabled) inventory.declare("cube-face",{},{trackCube,cubeDepth},{},FramePlan::Operation::Render,true);
    auto e=[command renderCommandEncoderWithDescriptor:pass];
    e.label=@"Track cube face";
    inventory.render("cube-face",pass);
    [e setRenderPipelineState:cubePipeline];
    [e setDepthStencilState:nativeDepth];
    auto camera=fo2scene::cubeCamera(cubeFace,cubeDraws.front().params.camera);
    for (auto& draw:cubeDraws) {
        if (draw.bounded && !fo2scene::cubeVisible(cubeFace,camera,draw.box.lo,draw.box.hi)) {
            ++cubeCulled;
            continue;
        }
        ++cubeMeshes;
        draw.params.camera=camera;
        draw.params.projection=fo2scene::cubeProjection;
        uint32_t flags=(draw.detail?1u:0u)|(draw.tree?2u:0u)|(draw.cutout?4u:0u);
        inventory.bind(draw.vb.buffer,draw.vb.offset,"vertex");
        inventory.bind(draw.ib.buffer,draw.ib.offset,"index",size_t(draw.count)*2);
        [e setVertexBuffer:draw.vb.buffer offset:draw.vb.offset atIndex:0];
        inventory.constants();
        [e setVertexBytes:&draw.params length:sizeof(draw.params) atIndex:1];
        inventory.constants();
        [e setFragmentBytes:&flags length:4 atIndex:0];
        inventory.input(draw.base);
        inventory.input(draw.detail);
        [e setFragmentTexture:draw.base atIndex:0];
        inventory.sample(draw.base);
        inventory.sample(draw.detail);
        [e setFragmentTexture:draw.detail ? draw.detail : draw.base atIndex:1];
        [e drawIndexedPrimitives:draw.strip?MTLPrimitiveTypeTriangleStrip:MTLPrimitiveTypeTriangle
           indexCount:draw.count indexType:MTLIndexTypeUInt16 indexBuffer:draw.ib.buffer indexBufferOffset:draw.ib.offset];
    }
    [e endEncoding];
    if (inventory.enabled) {
        inventory.composition("graph-cube",{},trackCube);
        if (!inventory.events.back().writes.count(inventory.key(cubeDepth)))
            throw std::logic_error("Missing cube depth");
        inventory.tag(("cube-face-"+std::to_string(cubeFace)).c_str());
    }
    ++passes;
    ++cubeUpdates;
    cubeDraws.clear();
    cubeFace=(cubeFace+1)%6;
    if (cubeReady<6) ++cubeReady;
}
