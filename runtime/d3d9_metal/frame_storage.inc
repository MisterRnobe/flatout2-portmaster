// The scene, post, atmosphere and display segments arrive incrementally.
// Keep one tracked block per display size. Every image starts at byte zero
// and is registered with LiveFrameGraph before its first scheduled use.
id<MTLHeap> frameHeap=nil;
const bool reuseFrameImages=!std::getenv("FO2_FRAME_HEAP_BASELINE");
bool sharedFrameImage(id<MTLTexture> texture) const {
    return frameHeap && texture.heap==frameHeap;
}

id<MTLTexture> frameTexture(MTLTextureDescriptor* desc,const char* name,bool anchor=false) {
    if (@available(macOS 10.15,iOS 13.0,*)) {
        if (!reuseFrameImages || (!anchor && !frameHeap)) return nil;
        auto size=[device heapTextureSizeAndAlignWithDescriptor:desc].size;
        if (!size) return nil;
        if (anchor) {
            if (![device supportsFamily:MTLGPUFamilyApple6] && ![device supportsFamily:MTLGPUFamilyMac2])
                return nil;
            auto config=[MTLHeapDescriptor new];
            config.type=MTLHeapTypePlacement;
            config.storageMode=MTLStorageModePrivate;
            config.hazardTrackingMode=MTLHazardTrackingModeTracked;
            config.size=size;
            frameHeap=[device newHeapWithDescriptor:config];
            if (!frameHeap || frameHeap.hazardTrackingMode!=MTLHazardTrackingModeTracked) {
                frameHeap=nil;
                return nil;
            }
        }
        if (size>frameHeap.size) return nil;
        auto texture=[frameHeap newTextureWithDescriptor:desc offset:0];
        if (!texture && anchor) frameHeap=nil;
        if (texture && (inventory.enabled || measureBuffers))
            std::fprintf(stderr,"[FO2 FRAME HEAP] image=%s width=%zu height=%zu bytes=%zu heap=%zu\n",
                         name,size_t(desc.width),size_t(desc.height),size_t(size),size_t(frameHeap.size));
        return texture;
    }
    return nil;
}

void discardFrameStorage() {
    // Already submitted work and the live graph retain the old textures.
    if (sharedFrameImage(aaWeights)) aaWeights=nil;
    if (sharedFrameImage(atmosphereScratch)) atmosphereScratch=nil;
    if (ssrHalf && sharedFrameImage(image(ssrHalf))) ssrHalf.reset();
    frameHeap=nil;
}

// Bind before scheduling the trace and composite. Standalone diagnostics
// can run before scene completion and use independent textures.
FramePlan::Id bindFrameReflection() {
    if (!frameHeap) return 0;
    const auto [w,h]=reflectionGrid(width,height,reflectionMode()==ReflectionMode::SSR);
    if (!ssrHalf || ssrHalf->width!=w || ssrHalf->height!=h || !sharedFrameImage(image(ssrHalf))) {
        auto texture=frameTexture(postDescriptor(w,h,MTLPixelFormatRGBA8Unorm),"reflection");
        if (!texture) return 0;
        ssrHalf=std::make_shared<Image>();
        ssrHalf->width=w;
        ssrHalf->height=h;
        auto gpu=std::make_shared<GPUImage>();
        gpu->value=texture;
        gpu->version=ssrHalf->version;
        ssrHalf->allocation.set(gpu);
    }
    return frameImage(image(ssrHalf),FramePlan::Lifetime::Transient);
}
