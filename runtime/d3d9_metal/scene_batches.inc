// Encoder state is local to one pass. A blit or a fullscreen pass can
// change bindings outside the scene setters and must invalidate the cache.
struct Bindings {
    InlineConstants<80> lighting;
    InlineConstants<128> cascades;
    id<MTLRenderPipelineState> pipeline=nil;
    id<MTLDepthStencilState> depth=nil;
    id<MTLTexture> textures[16]{};
    id<MTLSamplerState> samplers[16]{};
} bindings;
const bool batchEnabled=std::getenv("FO2_BATCH_BASELINE")==nullptr;
const bool joinStatic=batchEnabled && !std::getenv("FO2_STATIC_BASELINE");
const bool cacheStatic=joinStatic && !std::getenv("FO2_INDEX_BASELINE");
fo2scene::StaticIndexCache<id<MTLBuffer>> staticCache;
std::vector<uint16_t> staticIndices;
struct BatchStats {
    uint64_t contiguousCalls=0,motion=0,motionCalls=0;
    uint64_t joined=0,runs=0,indexBytes=0,indexHits=0,indexSaved=0;
    uint64_t scene=0,sceneCalls=0,shadow=0,shadowCalls=0,sets=0,skips=0;
} batches;

template<class T> bool changeBinding(T& old,T value) {
    if (batchEnabled && value && old==value) {
        if (measureBuffers) ++batches.skips;
        return false;
    }
    old=value;
    if (measureBuffers) ++batches.sets;
    return true;
}
template<size_t N> void setMaterialBytes(InlineConstants<N>& slot,const void* bytes,unsigned index) {
    if (measureBuffers) ++materialStats.constants;
    if (reuseMaterials && !slot.update(bytes)) {
        if (measureBuffers) {
            ++materialStats.constantHits;
            materialStats.savedBytes+=N;
        }
        return;
    }
    inventory.constants();
    [encoder setFragmentBytes:bytes length:N atIndex:index];
}
void setPipeline(id<MTLRenderPipelineState> pipeline) {
    if (changeBinding(bindings.pipeline,pipeline)) [encoder setRenderPipelineState:pipeline];
}
void setDepth(id<MTLDepthStencilState> depth) {
    if (changeBinding(bindings.depth,depth)) [encoder setDepthStencilState:depth];
}
void setTexture(unsigned slot,id<MTLTexture> texture) {
    inventory.input(texture);
    if (changeBinding(bindings.textures[slot],texture)) {
        if (!liveFrame.inPresentation()) sampleGeometry(texture);
        inventory.sample(texture);
        [encoder setFragmentTexture:texture atIndex:slot];
    }
}
void setSampler(unsigned slot,id<MTLSamplerState> state) {
    if (changeBinding(bindings.samplers[slot],state)) [encoder setFragmentSamplerState:state atIndex:slot];
}

template<class Pair>
static InstanceGeometry geometryKey(const Pair& buffers,const fo2scene::Item& item,unsigned cutout=0) {
    return {uintptr_t((__bridge void*)buffers.vb.buffer),uintptr_t((__bridge void*)buffers.ib.buffer),
            buffers.vb.offset,buffers.ib.offset,item.count(),item.mesh.strip,cutout};
}

template<class Params,class Pair>
void drawBatch(id<MTLRenderCommandEncoder> e,const Pair& buffers,const InstanceGeometry& key,
               InstanceBatch<Params>& batch,bool shadow) {
    const auto count=batch.finish();
    bindBuffer(buffers.vb.buffer,buffers.vb.offset,"vertex");
    bindBuffer(buffers.ib.buffer,buffers.ib.offset,"index",size_t(key.count)*2);
    [e setVertexBuffer:buffers.vb.buffer offset:buffers.vb.offset atIndex:0];
    inventory.constants();
    [e setVertexBytes:batch.data length:sizeof(Params)*count atIndex:1];
    [e drawIndexedPrimitives:key.strip ? MTLPrimitiveTypeTriangleStrip : MTLPrimitiveTypeTriangle
         indexCount:key.count indexType:MTLIndexTypeUInt16 indexBuffer:buffers.ib.buffer
         indexBufferOffset:buffers.ib.offset instanceCount:count];
    if (measureBuffers) {
        if (shadow) { batches.shadow+=count; ++batches.shadowCalls; }
        else { batches.scene+=count; ++batches.sceneCalls; }
    }
}
