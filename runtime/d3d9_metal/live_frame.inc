// Included in Renderer::Impl. Retain the parent of each participating
// attachment until display so allocator address reuse cannot alias images.
LiveFrameGraph liveFrame;
struct FrameImage { id<MTLTexture> texture; FramePlan::Id slot; };
std::unordered_map<uintptr_t,FrameImage> frameImages;
FrameUploads frameUploads;
static uintptr_t bufferKey(id<MTLBuffer> buffer) {
    return uintptr_t((__bridge void*)buffer);
}
void copiedBuffer(id<MTLBuffer> buffer) {
    if (buffer && !liveFrame.inPresentation()) frameUploads.copied(bufferKey(buffer));
    inventory.copied(buffer);
}
void copiedSlice(id<MTLBuffer> buffer,size_t offset,size_t size) {
    if (!liveFrame.inPresentation()) frameUploads.append(bufferKey(buffer),offset,size,buffer.length);
    inventory.copiedRange(buffer,offset,size);
}
void bindBuffer(id<MTLBuffer> buffer,size_t offset,const char* role,size_t length=1) {
    if (buffer && !liveFrame.inPresentation()) frameUploads.bind(liveFrame,bufferKey(buffer),offset,length);
    inventory.bind(buffer,offset,role,length);
}
template<class Range>
void replayInputs(const Range& draws,std::vector<FramePlan::Id>& inputs) {
    for (const auto& draw:draws) {
        frameUploads.bind(liveFrame,bufferKey(draw.vb.buffer),draw.vb.offset);
        frameUploads.bind(liveFrame,bufferKey(draw.ib.buffer),draw.ib.offset,size_t(draw.count)*2);
    }
    frameUploads.publish(liveFrame,inputs);
}
bool frameSun=false,frameProbe=false;

FramePlan::Id frameImage(id<MTLTexture> texture,FramePlan::Lifetime life=FramePlan::Lifetime::Imported) {
    if (!texture) return 0;
    while (texture.parentTexture) texture=texture.parentTexture;
    auto key=uintptr_t((__bridge void*)texture);
    auto found=frameImages.find(key);
    if (found!=frameImages.end()) return found->second.slot;
    auto slot=sharedFrameImage(texture) ?
        liveFrame.sharedImage(uintptr_t((__bridge void*)frameHeap)) : liveFrame.image(life);
    frameImages.emplace(key,FrameImage{texture,slot});
    return slot;
}

FramePlan::Description attachments(const char* name,MTLRenderPassDescriptor* p) {
    FramePlan::Description desc;
    desc.name=name;
    auto attach=[&](MTLRenderPassAttachmentDescriptor* attachment) {
        if (!attachment.texture) return;
        auto slot=frameImage(attachment.texture);
        if (attachment.loadAction==MTLLoadActionLoad) desc.loads.push_back(slot);
        desc.writes.push_back(slot);
    };
    for (unsigned i=0;i<3;++i) attach(p.colorAttachments[i]);
    attach(p.depthAttachment);
    attach(p.stencilAttachment);
    return desc;
}

// Materials share a physical encoder. Record each actual sampled image once,
// including render targets that were produced by an earlier pass.
void sampleGeometry(id<MTLTexture> texture) {
    if (!texture) return;
    auto id=frameImage(texture,texture==trackCube ? FramePlan::Lifetime::History : FramePlan::Lifetime::Imported);
    auto& reads=liveFrame.renderInputs();
    if (std::find(reads.begin(),reads.end(),id)==reads.end()) reads.push_back(id);
}

// One node per shared encoder. All draws have arrived by this point,
// including alpha draws, HUD and material packets sharing its targets.
void finishGeometry() {
    if (liveFrame.inPresentation()) {
        [encoder endEncoding];
        return;
    }
    auto& samples=liveFrame.renderInputs();
    if (passSamplesDepth) samples.push_back(frameImage(passDepth));
    if (frameSun) samples.push_back(frameImage(sunMap));
    if (frameProbe) samples.push_back(frameImage(trackCube,FramePlan::Lifetime::History));
    frameUploads.publish(liveFrame,samples);
    liveFrame.endRender([&]{[encoder endEncoding];});
    frameSun=frameProbe=false;
}

// Full-surface copies use one encoder. Resolve all sources and targets
// before issuing the pass, including optional snapshot attachments.
using TexturePair=std::pair<id<MTLTexture>,id<MTLTexture>>;
void copyImages(const char* name,const std::vector<TexturePair>& images,const char* tag,
                FramePlan::Lifetime life=FramePlan::Lifetime::Transient) {
    FramePlan::Description desc{name,FramePlan::Operation::Copy};
    for (const auto& pair:images) {
        auto src=pair.first,dst=pair.second;
        if (!src || !dst || src.width<dst.width || src.height<dst.height)
            throw error("Invalid full surface copy");
        desc.samples.push_back(frameImage(src));
        desc.writes.push_back(frameImage(dst,life));
    }
    liveFrame.issue(std::move(desc),[&] {
        if (inventory.enabled) inventory.declare(name,{},{},{},FramePlan::Operation::Copy,true);
        auto blit=[command blitCommandEncoder];
        inventory.transfer(name,nil,nil);
        inventory.tag(tag);
        for (const auto& pair:images) {
            auto src=pair.first,dst=pair.second;
            inventory.input(src);
            inventory.output(dst);
            inventory.sample(src);
            inventory.write(dst);
            [blit copyFromTexture:src sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                       sourceSize:MTLSizeMake(dst.width,dst.height,1)
                        toTexture:dst destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
        }
        [blit endEncoding];
    });
}

void finishLiveFrame() {
    if (inventory.enabled) {
        liveFrame.verify();
        const auto& plan=liveFrame.description();
        const auto& waves=liveFrame.schedule().waves;
        const auto& encoded=liveFrame.encoded().waves;
        size_t width=0,position=0,moved=0;
        for (const auto& wave:waves) {
            width=std::max(width,wave.size());
            for (auto id:wave) moved+=id!=position++;
        }
        unsigned scene=0,display=0,shadow=0,buffers=0,textures=0,copies=0,reads=0,replay=0;
        for (const auto& pass:plan.passes()) {
            if (pass.name=="surface-copy") {
                bool source=false;
                for (auto read:pass.reads)
                    source|=read.sampled && plan.resources()[read.version.resource-1].kind==FramePlan::Kind::Image;
                if (!source || pass.writes.empty()) throw error("Incomplete surface copy");
                ++copies;
            }
            if (pass.name=="readback") ++reads;
        }
        for (auto edge:plan.edges()) {
            if (edge.source==FramePlan::external || edge.hazard!=FramePlan::Hazard::RAW) continue;
            const auto& src=plan.passes()[edge.source].name;
            const auto& dst=plan.passes()[edge.destination].name;
            if (src=="texture-upload") ++textures;
            if (src=="cpu-upload") {
                ++buffers;
                if (dst=="object-motion" || dst=="cube-face") ++replay;
            }
            if ((src=="hdr" || src=="water-depth") && dst=="resolve") ++scene;
            if (dst=="overlay") ++display;
            if (src=="sun" && (dst=="hdr" || dst=="water-depth")) ++shadow;
        }
        std::fprintf(stderr,"[FO2 LIVE GRAPH] frame=%llu race=%d nodes=%zu edges=%zu scene=%u overlay=%u shadows=%u transfers=%zu buffers=%u textures=%u copies=%u reads=%u replay=%u waves=%zu encoded=%zu width=%zu moved=%zu deferred=%zu streams=%zu direct=%zu segments=%zu\n",
            (unsigned long long)frames,int(fo2MetalRaceActive()),plan.passes().size(),plan.edges().size(),scene,display,shadow,liveFrame.storageTransfers(),
            buffers,textures,copies,reads,replay,waves.size(),encoded.size(),width,moved,liveFrame.completedUploads(),
            liveFrame.streamedPasses(),liveFrame.directPasses(),liveFrame.segmentPasses());
    }
    liveFrame={};
    frameImages.clear();
    frameUploads={};
}
