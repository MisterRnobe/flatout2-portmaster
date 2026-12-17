// Diagnostic only. Observe the existing encoder order without retaining
// textures, splitting encoders or introducing a GPU synchronization point.
struct PassInventory {
    const bool enabled=[] {
        const auto* value=std::getenv("FO2_PASS_INVENTORY");
        return value && !std::strcmp(value,"1");
    }();
    struct Event {
        std::string name;
        std::set<unsigned> samples,loads,writes;
        std::set<std::string> tags;
    };
    std::vector<Event> events;
    std::unordered_map<const void*,unsigned> ids;

    unsigned key(id<MTLTexture> texture) {
        // Views (including sRGB aliases) share the parent's storage.
        // Conservatively group all faces, levels and depth/stencil aspects.
        while (texture.parentTexture) texture=texture.parentTexture;
        return ids.emplace((__bridge const void*)texture,unsigned(ids.size()+1)).first->second;
    }
    void sample(id<MTLTexture> texture) {
        if (enabled && texture) events.back().samples.insert(key(texture));
    }
    void write(id<MTLTexture> texture) {
        if (enabled && texture) events.back().writes.insert(key(texture));
    }
    void tag(const char* role) {
        if (enabled) events.back().tags.insert(role);
    }
    void start(const char* name) {
        events.emplace_back();
        events.back().name=name;
    }
    void attachment(MTLRenderPassAttachmentDescriptor* a) {
        if (!a.texture) return;
        auto id=key(a.texture);
        if (a.loadAction==MTLLoadActionLoad) events.back().loads.insert(id);
        // Even a discarded attachment needs exclusive access during the pass.
        events.back().writes.insert(id);
    }
    void render(const char* name,MTLRenderPassDescriptor* p) {
        if (!enabled) return;
        start(name);
        for (unsigned i=0;i<3;++i) attachment(p.colorAttachments[i]);
        attachment(p.depthAttachment);
        attachment(p.stencilAttachment);
    }
    void transfer(const char* name,id<MTLTexture> src,id<MTLTexture> dst) {
        if (!enabled) return;
        start(name);
        sample(src);
        write(dst);
    }
    void finish(uint64_t frame,bool race) {
        std::string row;
        for (const auto& event:events) {
            if (!row.empty()) row+=';';
            row+=event.name;
            for (auto* values:{&event.samples,&event.loads,&event.writes}) {
                row+='|';
                for (auto id:*values) { row+=std::to_string(id); row+=','; }
            }
            row+='|';
            for (const auto& tag:event.tags) { row+=tag; row+=','; }
        }
        std::fprintf(stderr,"[FO2 PASS INVENTORY] frame=%llu race=%d count=%zu %s\n",
                     (unsigned long long)frame,int(race),events.size(),row.c_str());
        events.clear();
        ids.clear();
    }
};
