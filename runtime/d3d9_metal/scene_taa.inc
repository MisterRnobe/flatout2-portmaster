// Display-space history stays separate from the presentation target and HUD.
id<MTLTexture> temporalInput=nil,temporalRead=nil,temporalWrite=nil;
id<MTLRenderPipelineState> temporalState=nil;
bool temporalFailed=false,temporalActive=false,temporalValid=false,temporalDone=false;
uint64_t temporalFrames=0;
float jitterX=0,jitterY=0;
static bool temporalEnabled() {
    static const bool enabled=[] {
        auto s=std::getenv("FO2_SCENE_TAA");
        return s && !std::strcmp(s,"1");
    }();
    return enabled;
}
bool prepareTemporal(id<MTLTexture> output) {
    if (temporalFailed || output.pixelFormat!=MTLPixelFormatRGBA8Unorm) return false;
    if (!temporalState) {
        const char* text=
#include "scene_taa_msl.inc"
        ;
        NSError* err=nil;
        auto lib=[device newLibraryWithSource:[NSString stringWithUTF8String:text] options:nil error:&err];
        if (lib) {
            auto d=[MTLRenderPipelineDescriptor new];
            d.vertexFunction=[lib newFunctionWithName:@"temporalVS"];
            d.fragmentFunction=[lib newFunctionWithName:@"temporalFS"];
            d.colorAttachments[0].pixelFormat=output.pixelFormat;
            d.colorAttachments[1].pixelFormat=MTLPixelFormatRGBA16Float;
            temporalState=[device newRenderPipelineStateWithDescriptor:d error:&err];
        }
        if (!temporalState) {
            NSLog(@"Scene TAA unavailable: %@",err);
            temporalFailed=true;
            return false;
        }
    }
    auto w=output.width,h=output.height;
    if (!temporalInput || temporalInput.width!=w || temporalInput.height!=h) {
        temporalValid=false;
        temporalInput=postImage(w,h,output.pixelFormat);
        temporalRead=postImage(w,h,MTLPixelFormatRGBA16Float);
        temporalWrite=postImage(w,h,MTLPixelFormatRGBA16Float);
        if (!temporalInput || !temporalRead || !temporalWrite) {
            temporalInput=temporalRead=temporalWrite=nil;
            temporalFailed=true;
            NSLog(@"Scene TAA texture allocation failed");
            return false;
        }
    }
    return true;
}
void beginTemporal() {
    if (!fxActive && (!temporalEnabled() || motionMode()==2 || !prepareTemporal(hdrOutput))) return;
    temporalActive=!fxActive;
    // Eight centered Halton (2,3) offsets in pixel units.
    static constexpr float pattern[][2]={{0,-3},{-4,3},{4,-7},{-6,-1},{2,5},{-2,-5},{6,1},{-7,7}};
    auto& offset=pattern[frames%8];
    jitterX=(offset[0]+.875f)/16;
    jitterY=offset[1]/18;
}
void applyTemporal(id<MTLTexture> output) {
    auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture=output;
    pass.colorAttachments[1].texture=temporalWrite;
    for (unsigned i=0;i<2;++i) {
        pass.colorAttachments[i].loadAction=MTLLoadActionDontCare;
        pass.colorAttachments[i].storeAction=MTLStoreActionStore;
    }
    inventory.history(temporalRead);
    inventory.history(temporalWrite);
    if (inventory.enabled) inventory.declare("taa",{temporalInput,temporalRead,velocity,passDepth},{output,temporalWrite});
    auto e=[command renderCommandEncoderWithDescriptor:pass];
    e.label=@"Temporal antialiasing";
    inventory.render("taa",pass);
    inventory.sample(temporalInput);
    inventory.sample(temporalRead);
    inventory.sample(velocity);
    inventory.sample(passDepth);
    [e setRenderPipelineState:temporalState];
    [e setFragmentTexture:temporalInput atIndex:0];
    [e setFragmentTexture:temporalRead atIndex:1];
    [e setFragmentTexture:velocity atIndex:2];
    [e setFragmentTexture:passDepth atIndex:3];
    auto& m=history.current.projection;
    const float params[]={m[10]/m[11],m[14],float(temporalValid && history.valid),0};
    inventory.constants();
    [e setFragmentBytes:params length:sizeof(params) atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [e endEncoding];
    ++passes;
    std::swap(temporalRead,temporalWrite);
    temporalDone=temporalValid=true;
    ++temporalFrames;
}
