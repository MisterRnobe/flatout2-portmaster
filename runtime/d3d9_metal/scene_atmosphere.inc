// Final mixed scene, before the first recognized HUD draw.
id<MTLTexture> atmosphereDepth=nil, atmosphereScratch=nil;
id<MTLRenderPipelineState> atmospherePipeline=nil;
uint64_t atmospherePasses=0;
bool atmosphereDone=false;
fo2scene::SkyView atmosphereView{};

void finishAtmosphere(id<MTLTexture> color) {
    if (unifiedActive) endPass();
    auto depth=atmosphereDepth;
    atmosphereDepth=nil;
    if (!depth || color.pixelFormat!=MTLPixelFormatRGBA8Unorm ||
        depth.width!=color.width || depth.height!=color.height) return;
    if (!atmospherePipeline) {
        auto desc=[MTLRenderPipelineDescriptor new];
        desc.vertexFunction=[nativeLibrary newFunctionWithName:@"resolveVS"];
        desc.fragmentFunction=[nativeLibrary newFunctionWithName:@"atmosphereFS"];
        desc.colorAttachments[0].pixelFormat=color.pixelFormat;
        NSError* err=nil;
        atmospherePipeline=[device newRenderPipelineStateWithDescriptor:desc error:&err];
        if (!atmospherePipeline) {
            NSLog(@"Scene atmosphere unavailable: %@",err);
            return;
        }
    }
    if (!atmosphereScratch || atmosphereScratch.width!=color.width || atmosphereScratch.height!=color.height) {
        auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:color.pixelFormat
                      width:color.width height:color.height mipmapped:NO];
        desc.storageMode=MTLStorageModePrivate;
        desc.usage=MTLTextureUsageShaderRead;
        atmosphereScratch=frameTexture(desc,"atmosphere");
        if (!atmosphereScratch) atmosphereScratch=[device newTextureWithDescriptor:desc];
        if (!atmosphereScratch) return;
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
    auto e=pass(color,nil,false,nil,true);
    pendingGeometry.samples.push_back(frameImage(atmosphereScratch));
    pendingGeometry.samples.push_back(frameImage(depth));
    inventory.tag("atmosphere");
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
