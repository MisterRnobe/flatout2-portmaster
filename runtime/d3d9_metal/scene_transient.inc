// Only these three images are private to the scheduled post passes. The
// inspector can read the resolved color and weights after the graph ends.
const PostGraph* postStorageGraph=nullptr;
bool postStorageReuse=false;
id<MTLHeap> postHeap=nil;
size_t postSeparateBytes=0;
const bool reusePostImages=!std::getenv("FO2_POST_HEAP_BASELINE");

bool placePostImages(const PostGraph& graph,NSUInteger w,NSUInteger h) {
    if (@available(macOS 10.15,iOS 13.0,*)) {
        if (![device supportsFamily:MTLGPUFamilyApple6] && ![device supportsFamily:MTLGPUFamilyMac2])
            return false;
        auto glow=postDescriptor((w+3)/4,(h+3)/4,MTLPixelFormatRGBA16Float);
        auto edge=postDescriptor(w,h,MTLPixelFormatRG8Unorm);
        auto a=[device heapTextureSizeAndAlignWithDescriptor:glow];
        auto b=[device heapTextureSizeAndAlignWithDescriptor:edge];
        if (!a.size || !b.size || !a.align || !b.align) return false;
        using G=PostGraph;
        auto layout=graph.transientImages().place({{G::Highlights,a.size,a.align},
            {G::Scratch,a.size,a.align},{G::EdgeMap,b.size,b.align}});
        if (layout.bytes>=layout.separate) return false;
        auto desc=[MTLHeapDescriptor new];
        desc.type=MTLHeapTypePlacement;
        desc.storageMode=MTLStorageModePrivate;
        // Tracked heaps order all accesses to suballocations, including
        // overlapping textures and reuse by the next command buffer.
        desc.hazardTrackingMode=MTLHazardTrackingModeTracked;
        desc.size=layout.bytes;
        auto heap=[device newHeapWithDescriptor:desc];
        if (!heap || heap.hazardTrackingMode!=MTLHazardTrackingModeTracked || heap.size>=layout.separate)
            return false;
        auto first=[heap newTextureWithDescriptor:glow offset:layout.offsets.at(G::Highlights)];
        auto second=[heap newTextureWithDescriptor:glow offset:layout.offsets.at(G::Scratch)];
        auto edges=[heap newTextureWithDescriptor:edge offset:layout.offsets.at(G::EdgeMap)];
        if (!first || !second || !edges) return false;
        postHeap=heap;
        highlights=first;
        blurTemp=second;
        aaEdges=edges;
        postSeparateBytes=layout.separate;
        if (inventory.enabled || measureBuffers)
            std::fprintf(stderr,"[FO2 POST HEAP] width=%zu height=%zu separate=%zu heap=%zu saved=%zu\n",
                size_t(w),size_t(h),layout.separate,size_t(heap.size),layout.separate-heap.size);
        return true;
    }
    return false;
}

void preparePostImages(const PostGraph& graph,id<MTLTexture> scene,id<MTLTexture> output,bool reuse) {
    if (!scene && !output) return;
    auto w=(scene.width+3)/4,h=(scene.height+3)/4;
    bool sameBloom=highlights && blurTemp && highlights.width==w && highlights.height==h;
    bool sameEdges=aaEdges && aaEdges.width==output.width && aaEdges.height==output.height;
    if (postStorageGraph==&graph && postStorageReuse==reuse && (!scene || sameBloom) && (!output || sameEdges)) return;
    postStorageGraph=&graph;
    postStorageReuse=reuse;
    if (reuse && scene && output && scene.width==output.width && scene.height==output.height &&
        placePostImages(graph,output.width,output.height)) return;
    // Detach all aliases together before using independent allocations.
    if (postHeap) {
        highlights=blurTemp=aaEdges=nil;
        postHeap=nil;
        postSeparateBytes=0;
        sameBloom=sameEdges=false;
    }
    if (scene && !sameBloom) {
        highlights=postImage(w,h,MTLPixelFormatRGBA16Float);
        blurTemp=postImage(w,h,MTLPixelFormatRGBA16Float);
    }
    if (output && !sameEdges) aaEdges=postImage(output.width,output.height,MTLPixelFormatRG8Unorm);
}
