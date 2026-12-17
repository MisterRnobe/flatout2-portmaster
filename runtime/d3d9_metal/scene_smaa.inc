// Included in Renderer::Impl. The resolve writes directly to aaInput, so
// the three AA passes need no copy of the full-size scene.
id<MTLTexture> aaInput=nil,aaEdges=nil,aaWeights=nil;
id<MTLRenderPipelineState> aaEdgeState=nil,aaWeightState=nil,aaBlendState=nil;
uint64_t aaFrames=0;
bool aaFailed=false,aaDone=false;

bool prepareAA(id<MTLTexture> output) {
    if (aaFailed || output.pixelFormat!=MTLPixelFormatRGBA8Unorm) return false;
    if (!aaBlendState) {
        const char* text=
#include "scene_smaa_msl.inc"
        ;
        NSError* err=nil;
        auto library=[device newLibraryWithSource:[NSString stringWithUTF8String:text] options:nil error:&err];
        if (library) {
            aaEdgeState=postState(@"aaEdges",MTLPixelFormatRG8Unorm,library);
            aaWeightState=postState(@"aaWeights",MTLPixelFormatRGBA8Unorm,library);
            aaBlendState=postState(@"aaBlend",output.pixelFormat,library);
        }
        if (!aaEdgeState || !aaWeightState || !aaBlendState) {
            NSLog(@"Scene SMAA unavailable: %@",err);
            aaFailed=true;
            return false;
        }
    }
    auto w=output.width,h=output.height;
    if (!aaInput || aaInput.width!=w || aaInput.height!=h) {
        aaInput=postImage(w,h,output.pixelFormat);
        aaWeights=nil;
    }
    if (!aaWeights) {
        auto desc=postDescriptor(w,h,MTLPixelFormatRGBA8Unorm);
        if (sharedFrameImage(hdrLayer)) aaWeights=frameTexture(desc,"weights");
        if (!aaWeights) aaWeights=[device newTextureWithDescriptor:desc];
        if (!aaInput || !aaWeights) {
            aaInput=aaWeights=nil;
            aaFailed=true;
            NSLog(@"Scene SMAA texture allocation failed");
            return false;
        }
    }
    return true;
}
void detectEdges(id<MTLTexture> src) {
    postDraw(@"SMAA edge detection",aaEdgeState,aaEdges,src,0,0);
}
void computeWeights() {
    postDraw(@"SMAA area weights",aaWeightState,aaWeights,aaEdges,0,0);
}
void blendAA(id<MTLTexture> src,id<MTLTexture> dst) {
    postDraw(@"SMAA neighbourhood blend",aaBlendState,dst,src,0,0,aaWeights);
    aaDone=true;
    ++aaFrames;
}
