// Included in Renderer::Impl. Retain the parent of each participating
// attachment until display so allocator address reuse cannot alias images.
LiveFrameGraph liveFrame;
struct FrameImage { id<MTLTexture> texture; FramePlan::Id slot; };
std::vector<FrameImage> frameImages;
bool presenting=false,frameSun=false,frameProbe=false;
FramePlan::Description pendingGeometry;

FramePlan::Id frameImage(id<MTLTexture> texture,FramePlan::Lifetime life=FramePlan::Lifetime::Imported) {
    if (!texture) return 0;
    while (texture.parentTexture) texture=texture.parentTexture;
    for (const auto& entry:frameImages)
        if (entry.texture==texture) return entry.slot;
    auto slot=sharedFrameImage(texture) ?
        liveFrame.sharedImage(uintptr_t((__bridge void*)frameHeap)) : liveFrame.image(life);
    frameImages.push_back({texture,slot});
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

// Effects share a physical encoder. Record each actual sampled image once,
// including render targets that were produced by an earlier pass.
void sampleEffect(id<MTLTexture> texture) {
    if (!texture) return;
    auto id=frameImage(texture);
    auto& reads=pendingGeometry.samples;
    if (std::find(reads.begin(),reads.end(),id)==reads.end()) reads.push_back(id);
}

// One node per shared encoder. All draws have arrived by this point,
// including alpha draws, HUD and material packets sharing its targets.
void sealGeometry() {
    if (presenting) return;
    auto& desc=pendingGeometry;
    if (passSamplesDepth) desc.samples.push_back(frameImage(passDepth));
    if (frameSun) desc.samples.push_back(frameImage(sunMap));
    if (frameProbe) desc.samples.push_back(frameImage(trackCube,FramePlan::Lifetime::History));
    liveFrame.seal(desc);
    frameSun=frameProbe=false;
}

void finishLiveFrame() {
    if (inventory.enabled) {
        liveFrame.verify();
        const auto& plan=liveFrame.description();
        unsigned scene=0,display=0,shadow=0;
        for (auto edge:plan.edges()) {
            if (edge.source==FramePlan::external || edge.hazard!=FramePlan::Hazard::RAW) continue;
            const auto& src=plan.passes()[edge.source].name;
            const auto& dst=plan.passes()[edge.destination].name;
            if ((src=="hdr" || src=="water-depth") && dst=="resolve") ++scene;
            if (dst=="overlay") ++display;
            if (src=="sun" && (dst=="hdr" || dst=="water-depth")) ++shadow;
        }
        std::fprintf(stderr,"[FO2 LIVE GRAPH] frame=%llu race=%d nodes=%zu edges=%zu scene=%u overlay=%u shadows=%u transfers=%zu\n",
            (unsigned long long)frames,int(fo2MetalRaceActive()),plan.passes().size(),plan.edges().size(),scene,display,shadow,liveFrame.storageTransfers());
    }
    liveFrame={};
    frameImages.clear();
    presenting=false;
}
