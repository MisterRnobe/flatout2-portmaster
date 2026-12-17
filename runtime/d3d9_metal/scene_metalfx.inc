// Only the unified 3D pass changes resolution. Guest resources retain their
// dimensions, including the backbuffer used by late effects, menus and HUD.
bool fxMasksWritten=false,fxStencilWritten=false;
bool fxActive=false,fxDone=false,fxValid=false,fxFailed=false;
uint64_t fxFrames=0;
id<MTLTexture> fxDepth=nil,fxFullDepth=nil,fxMaterial=nil,fxVehicle=nil;
id<MTLTexture> fxFullMaterial=nil,fxFullVehicle=nil,fxInput=nil;
id<MTLTexture> sceneDepth(id<MTLTexture> z) const {
    return fxActive && z==fxFullDepth ? fxDepth : z;
}

id<MTLTexture> fxOutput=nil,fxLayer=nil;
id<MTLRenderPipelineState> fxSeed=nil,fxRestore=nil,fxRestoreMasks=nil;
id<MTLDepthStencilState> fxDepthWrite=nil;
#if TARGET_OS_SIMULATOR
static double fxScale() { return 0.; }
bool seedFX(id<MTLTexture>,id<MTLTexture>) { return false; }
void resolveFX() {}
#else
id<MTLFXTemporalScaler> fxScaler=nil;
static double fxScale() {
    static const double value=[] {
        auto s=std::getenv("FO2_SCENE_METALFX");
        if (!s || !std::strcmp(s,"0")) return 0.;
        if (!std::strcmp(s,"1")) return 2./3.;
        char* end=nullptr;
        long n=std::strtol(s,&end,10);
        return !*end && n>=50 && n<=99 ? n/100. : 0.;
    }();
    return value;
}
bool configureFX(id<MTLTexture> z,unsigned w,unsigned h) {
    if (fxScaler && fxDepth.pixelFormat==z.pixelFormat && fxDepth.width==w && fxDepth.height==h &&
        fxOutput.width==width && fxOutput.height==height) return true;
    fxValid=false;
    if (![MTLFXTemporalScalerDescriptor supportsDevice:device]) return false;
    auto d=[MTLFXTemporalScalerDescriptor new];
    d.inputWidth=w; d.inputHeight=h; d.outputWidth=width; d.outputHeight=height;
    d.colorTextureFormat=d.outputTextureFormat=MTLPixelFormatRGBA8Unorm;
    d.depthTextureFormat=z.pixelFormat;
    d.motionTextureFormat=MTLPixelFormatRG16Float;
    fxScaler=[d newTemporalScalerWithDevice:device];
    if (!fxScaler) return false;
    auto allocate=[&](unsigned x,unsigned y,MTLPixelFormat format,MTLTextureUsage usage) {
        auto t=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:x height:y mipmapped:NO];
        t.usage=usage|MTLTextureUsageShaderRead|MTLTextureUsageRenderTarget;
        t.storageMode=MTLStorageModePrivate;
        return [device newTextureWithDescriptor:t];
    };
    fxDepth=allocate(w,h,z.pixelFormat,fxScaler.depthTextureUsage);
    fxInput=allocate(w,h,d.colorTextureFormat,fxScaler.colorTextureUsage);
    fxOutput=allocate(width,height,d.outputTextureFormat,fxScaler.outputTextureUsage);
    velocity=allocate(w,h,d.motionTextureFormat,fxScaler.motionTextureUsage);
    fxLayer=postImage(w,h,MTLPixelFormatRGBA16Float);
    fxMaterial=fxVehicle=nil;
    if (!fxInput || !fxOutput || !fxDepth || !velocity || !fxLayer) return false;
    const char* text=
#include "scene_metalfx_msl.inc"
    ;
    NSError* err=nil;
    auto lib=[device newLibraryWithSource:[NSString stringWithUTF8String:text] options:nil error:&err];
    if (!lib) { NSLog(@"MetalFX transfer shaders: %@",err);return false; }
    auto pipeline=[&](NSString* name,MTLPixelFormat format,bool masks) {
        auto desc=[MTLRenderPipelineDescriptor new];
        desc.vertexFunction=[lib newFunctionWithName:@"fxVS"];
        desc.fragmentFunction=[lib newFunctionWithName:name];
        desc.colorAttachments[0].pixelFormat=format;
        if (masks) desc.colorAttachments[1].pixelFormat=desc.colorAttachments[2].pixelFormat=MTLPixelFormatRGBA8Unorm;
        desc.depthAttachmentPixelFormat=z.pixelFormat;
        NSError* error=nil;
        auto state=[device newRenderPipelineStateWithDescriptor:desc error:&error];
        if (!state) NSLog(@"MetalFX transfer pipeline: %@",error);
        return state;
    };
    fxSeed=pipeline(@"fxSeed",fxLayer.pixelFormat,false);
    fxRestore=pipeline(@"fxRestore",d.outputTextureFormat,false);
    fxRestoreMasks=pipeline(@"fxRestoreMasks",d.outputTextureFormat,true);
    auto ds=[MTLDepthStencilDescriptor new];
    ds.depthCompareFunction=MTLCompareFunctionAlways;
    ds.depthWriteEnabled=YES;
    fxDepthWrite=[device newDepthStencilStateWithDescriptor:ds];
    if (!fxSeed || !fxRestore || !fxRestoreMasks || !fxDepthWrite) return false;
    std::fprintf(stderr,"[FO2 MetalFX] temporal %ux%u -> %ux%u\n",w,h,width,height);
    return true;
}
void transferFX(bool seed,id<MTLTexture> source,id<MTLTexture> target) {
    bool masks=!seed && fxFullMaterial && fxFullVehicle;
    auto p=[MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture=target;
    if (masks) {
        p.colorAttachments[1].texture=fxFullMaterial;
        p.colorAttachments[2].texture=fxFullVehicle;
    }
    for (unsigned i=0;i<(masks?3u:1u);++i) {
        p.colorAttachments[i].loadAction=MTLLoadActionDontCare;
        p.colorAttachments[i].storeAction=MTLStoreActionStore;
    }
    p.depthAttachment.texture=seed ? fxDepth : fxFullDepth;
    p.depthAttachment.loadAction=MTLLoadActionDontCare;
    p.depthAttachment.storeAction=MTLStoreActionStore;
    if (inventory.enabled) inventory.declare(seed ? "fx-seed" : "fx-restore",
        {source,seed ? fxFullDepth : fxDepth,masks ? fxMaterial : nil,masks ? fxVehicle : nil},
        {target,seed ? fxDepth : fxFullDepth,masks ? fxFullMaterial : nil,masks ? fxFullVehicle : nil});
    auto e=[command renderCommandEncoderWithDescriptor:p];
    e.label=seed ? @"MetalFX seed scene" : @"MetalFX restore scene and depth";
    inventory.render(seed ? "fx-seed" : "fx-restore",p);
    inventory.sample(source);
    inventory.sample(seed ? fxFullDepth : fxDepth);
    if (masks) {inventory.sample(fxMaterial);inventory.sample(fxVehicle);}
    [e setRenderPipelineState:seed ? fxSeed : masks ? fxRestoreMasks : fxRestore];
    [e setDepthStencilState:fxDepthWrite];
    [e setFragmentTexture:source atIndex:0];
    [e setFragmentTexture:seed ? fxFullDepth : fxDepth atIndex:1];
    if (masks) {
        [e setFragmentTexture:fxMaterial atIndex:2];
        [e setFragmentTexture:fxVehicle atIndex:3];
    }
    float params[]={1.f/target.width,1.f/target.height,jitterX/fxDepth.width,jitterY/fxDepth.height};
    inventory.constants();
    [e setFragmentBytes:params length:sizeof(params) atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [e endEncoding];
    ++passes;
}
bool seedFX(id<MTLTexture> output,id<MTLTexture> z) {
    if (!fxScale() || fxFailed || motionFailed || motionDone || motionMode()==2 ||
        output.pixelFormat!=MTLPixelFormatRGBA8Unorm || z.width!=width || z.height!=height) return false;
    unsigned w=std::lround(width*fxScale()),h=std::lround(height*fxScale());
    if (!configureFX(z,w,h)) {
        NSLog(@"MetalFX unavailable, using native resolution");
        fxFailed=true;
        return false;
    }
    if (debugEnabled && debugCaptureMaterials && !fxMaterial) {
        fxMaterial=postImage(w,h,MTLPixelFormatRGBA8Unorm);
        fxVehicle=postImage(w,h,MTLPixelFormatRGBA8Unorm);
        if (!fxMaterial || !fxVehicle) {
            NSLog(@"MetalFX mask allocation failed");
            fxFailed=true;
            return false;
        }
    }
    endPass();
    begin();
    fxFullDepth=z;
    fxFullMaterial=fxFullVehicle=nil;
    std::swap(hdrLayer,fxLayer);
    transferFX(true,output,hdrLayer);
    fxMasksWritten=fxStencilWritten=false;
    fxActive=true;
    ++seeds;
    return true;
}
void resolveFX() {
    if (motionDone) {
        fxScaler.colorTexture=fxInput;
        fxScaler.outputTexture=fxOutput;
        fxScaler.depthTexture=fxDepth;
        fxScaler.motionTexture=velocity;
        fxScaler.motionVectorScaleX=fxInput.width;
        fxScaler.motionVectorScaleY=fxInput.height;
        fxScaler.depthReversed=NO;
        fxScaler.jitterOffsetX=-jitterX;
        fxScaler.jitterOffsetY=-jitterY;
        fxScaler.reset=!fxValid || !history.valid;
        if (inventory.enabled) inventory.declare("fx-scale",{fxInput,fxDepth,velocity},{fxOutput},{},FramePlan::Operation::Compute);
        [fxScaler encodeToCommandBuffer:command];
        inventory.transfer("fx-scale",fxInput,fxOutput,FramePlan::Operation::Compute);
        inventory.sample(fxDepth);
        inventory.sample(velocity);
        ++fxFrames;
        fxDone=fxValid=true;
    }
    transferFX(false,motionDone ? fxOutput : fxInput,hdrOutput);
    fxFullMaterial=fxFullVehicle=fxFullDepth=nil;
    std::swap(hdrLayer,fxLayer);
    fxActive=false;
}
#endif
