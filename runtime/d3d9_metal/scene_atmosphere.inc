// Final mixed scene, before the first recognized HUD draw.
id<MTLTexture> atmosphereDepth=nil, atmosphereScratch=nil;
id<MTLRenderPipelineState> atmospherePipeline=nil;
uint64_t atmospherePasses=0;
bool atmosphereDone=false;
fo2scene::SkyView atmosphereView{};

bool copyAtmosphere(id<MTLTexture> color,id<MTLTexture> depth) {
    atmosphereDepth=nil;
    if (!depth || color.pixelFormat!=MTLPixelFormatRGBA8Unorm ||
        depth.width!=color.width || depth.height!=color.height) return false;
    if (!atmospherePipeline) {
        auto desc=[MTLRenderPipelineDescriptor new];
        desc.vertexFunction=[nativeLibrary newFunctionWithName:@"resolveVS"];
        desc.fragmentFunction=[nativeLibrary newFunctionWithName:@"atmosphereFS"];
        desc.colorAttachments[0].pixelFormat=color.pixelFormat;
        NSError* err=nil;
        atmospherePipeline=[device newRenderPipelineStateWithDescriptor:desc error:&err];
        if (!atmospherePipeline) {
            NSLog(@"Scene atmosphere unavailable: %@",err);
            return false;
        }
    }
    if (!atmosphereScratch || atmosphereScratch.width!=color.width || atmosphereScratch.height!=color.height) {
        auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:color.pixelFormat
                      width:color.width height:color.height mipmapped:NO];
        desc.storageMode=MTLStorageModePrivate;
        desc.usage=MTLTextureUsageShaderRead;
        atmosphereScratch=frameTexture(desc,"atmosphere");
        if (!atmosphereScratch) atmosphereScratch=[device newTextureWithDescriptor:desc];
        if (!atmosphereScratch) return false;
    }
    endPass();
    begin();
    if (inventory.enabled) {
        inventory.key(atmosphereScratch,PassInventory::Life::Transient);
        inventory.declare("atmosphere-copy",{color},{atmosphereScratch},{},FramePlan::Operation::Copy);
    }
    liveFrame.seal({"atmosphere-copy",FramePlan::Operation::Copy,false,
                    {frameImage(color)},{},{frameImage(atmosphereScratch,FramePlan::Lifetime::Transient)}});
    auto copy=[command blitCommandEncoder];
    inventory.transfer("atmosphere-copy",color,atmosphereScratch);
    [copy copyFromTexture:color sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
          sourceSize:MTLSizeMake(color.width,color.height,1) toTexture:atmosphereScratch
          destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
    [copy endEncoding];
    inventory.tag("graph-atmosphere-copy");
    return true;
}

void resolveAtmosphere(id<MTLTexture> color,id<MTLTexture> depth) {
    auto e=pass(color,nil,false,nil,true);
    pendingGeometry.samples.push_back(frameImage(atmosphereScratch));
    pendingGeometry.samples.push_back(frameImage(depth));
    inventory.tag("atmosphere");
    inventory.tag("graph-atmosphere");
    inventory.input(atmosphereScratch);
    inventory.input(depth);
    inventory.sample(atmosphereScratch);
    inventory.sample(depth);
    bindings={};
    [e setRenderPipelineState:atmospherePipeline];
    [e setFragmentTexture:atmosphereScratch atIndex:0];
    [e setFragmentTexture:depth atIndex:1];
    inventory.constants();
    [e setFragmentBytes:&atmosphereView length:sizeof(atmosphereView) atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    atmosphereDone=true;
    ++atmospherePasses;
}

void prepareHud(const Draw& d) {
    const auto& viewport=d.raster.viewport;
    const bool full=d.color->width==width && d.color->height==height &&
        viewport[0]==0 && viewport[1]==0 && viewport[2]==width && viewport[3]==height;
    // A unified HDR resolve may already apply atmosphere and consume its depth.
    if (full && atmosphereDepth && unifiedActive) endPass();
    auto depth=atmosphereDepth;
    const bool atmosphere=depth && full;
    const bool capture=!lateSceneReady && debugEnabled && debugCaptureColor;
    if (!atmosphere && !capture) return;
    bool copied=false;
    using H=HudBoundaryGraph;
    H::get(atmosphere,capture).run([&](H::Step step,const FramePlan::Pass&) {
      switch (step) {
      case H::Step::CopyScene:
        copied=copyAtmosphere(image(d.color),depth);
        break;
      case H::Step::Atmosphere:
        if (copied) resolveAtmosphere(image(d.color),depth);
        break;
      case H::Step::SelectDepth:
        saveDebugDepth();
        break;
      case H::Step::Snapshot: {
        if (!full || !debugValid || selectedColorSource!=d.color) break;
        if(!lateScene||lateScene->width!=width||lateScene->height!=height)lateScene=colorImage();
        endPass();begin();
        auto copySrc=image(d.color),copyDst=image(lateScene);
        if (inventory.enabled) inventory.declare("pre-hud",{copySrc},{copyDst},{},FramePlan::Operation::Copy);
        liveFrame.seal({"pre-hud",FramePlan::Operation::Copy,false,
                        {frameImage(copySrc)},{},{frameImage(copyDst,FramePlan::Lifetime::Transient)}});
        auto blit=[command blitCommandEncoder];
        inventory.transfer("pre-hud",copySrc,copyDst);
        inventory.tag("graph-pre-hud");
        [blit copyFromTexture:copySrc sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                  sourceSize:MTLSizeMake(width,height,1) toTexture:copyDst
            destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];[blit endEncoding];
        lateSceneColorSource=selectedColorSource;lateSceneDepthSource=selectedDepthSource;lateSceneReady=true;
        break;
      }
      }
    });
}
