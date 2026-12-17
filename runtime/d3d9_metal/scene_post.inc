// Included in Renderer::Impl. All intermediate images stay on the GPU.
id<MTLTexture> exposureHistory=nil,exposureNext=nil,highlights=nil,blurTemp=nil;
id<MTLRenderPipelineState> meterState=nil,extractState=nil,blurState=nil;
uint64_t meterFrame=0,meterPasses=0,bloomPasses=0;
std::chrono::steady_clock::time_point meterTime{};
bool postFailed=false;

id<MTLTexture> postImage(NSUInteger w,NSUInteger h,MTLPixelFormat format) {
    auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h mipmapped:NO];
    desc.storageMode=MTLStorageModePrivate;
    desc.usage=MTLTextureUsageRenderTarget|MTLTextureUsageShaderRead;
    return [device newTextureWithDescriptor:desc];
}
id<MTLRenderPipelineState> postState(NSString* name,MTLPixelFormat format,id<MTLLibrary> custom=nil) {
    auto desc=[MTLRenderPipelineDescriptor new];
    auto library=custom ? custom : nativeLibrary;
    desc.vertexFunction=[library newFunctionWithName:(custom ? @"aaVS" : @"resolveVS")];
    desc.fragmentFunction=[library newFunctionWithName:name];
    desc.colorAttachments[0].pixelFormat=format;
    NSError* error=nil;
    auto state=[device newRenderPipelineStateWithDescriptor:desc error:&error];
    if (!state) {
        NSLog(@"Scene post %@ unavailable: %@",name,error);
        if (!custom) postFailed=true;
    }
    return state;
}
void postDraw(NSString* label,id<MTLRenderPipelineState> state,id<MTLTexture> dst,
              id<MTLTexture> src,float x,float y,id<MTLTexture> second=nil) {
    auto p=[MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture=dst;
    p.colorAttachments[0].loadAction=MTLLoadActionDontCare;
    p.colorAttachments[0].storeAction=MTLStoreActionStore;
    if (inventory.enabled) inventory.declare(label.UTF8String,{src,second},{dst});
    auto e=[command renderCommandEncoderWithDescriptor:p];
    e.label=label;
    if (inventory.enabled) {
        inventory.render(label.UTF8String,p);
        inventory.sample(src);
        inventory.sample(second);
    }
    [e setRenderPipelineState:state];
    [e setFragmentTexture:src atIndex:0];
    if (second) [e setFragmentTexture:second atIndex:1];
    const float params[]={x,y};
    inventory.constants();
    [e setFragmentBytes:params length:sizeof(params) atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [e endEncoding];
    ++passes;
}
bool meterScene() {
    if (postFailed) return false;
    if (!meterState) meterState=postState(@"meterFS",MTLPixelFormatR16Float);
    if (!meterState) return false;
    if (!exposureHistory) exposureHistory=postImage(1,1,MTLPixelFormatR16Float);
    if (!exposureNext) exposureNext=postImage(1,1,MTLPixelFormatR16Float);
    if (!exposureHistory || !exposureNext) return false;
    auto now=std::chrono::steady_clock::now();
    auto step=fo2scene::exposureStep(frames,meterFrame,std::chrono::duration<double>(now-meterTime).count(),
                                     meterTime!=std::chrono::steady_clock::time_point{});
    inventory.history(exposureHistory);
    inventory.history(exposureNext);
    postDraw(@"HDR exposure",meterState,exposureNext,hdrLayer,step.close,step.open,exposureHistory);
    auto previous=exposureHistory;
    exposureHistory=exposureNext;
    exposureNext=previous;
    meterTime=now;
    meterFrame=frames;
    ++meterPasses;
    return true;
}
bool bloomScene() {
    if (postFailed) return false;
    auto format=MTLPixelFormatRGBA16Float;
    if (!extractState) extractState=postState(@"highlightsFS",format);
    if (!blurState) blurState=postState(@"blurFS",format);
    if (!extractState || !blurState) return false;
    auto w=(hdrLayer.width+3)/4,h=(hdrLayer.height+3)/4;
    if (!highlights || !blurTemp || highlights.width!=w || highlights.height!=h) {
        highlights=postImage(w,h,format);
        blurTemp=postImage(w,h,format);
        if (!highlights || !blurTemp) return false;
    }
    postDraw(@"HDR highlights",extractState,highlights,hdrLayer,float(w),float(h));
    postDraw(@"HDR bloom X",blurState,blurTemp,highlights,1,0);
    postDraw(@"HDR bloom Y",blurState,highlights,blurTemp,0,1);
    ++bloomPasses;
    return true;
}
