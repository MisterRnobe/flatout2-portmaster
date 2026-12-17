// Diagnostic only. Observe the existing encoder order without retaining
// textures, splitting encoders or introducing a GPU synchronization point.
struct PassInventory {
    const bool enabled=[] {
        const auto* value=std::getenv("FO2_PASS_INVENTORY");
        return value && !std::strcmp(value,"1");
    }();
    using Operation=FramePlan::Operation;
    struct Event {
        Operation operation;
        std::string name;
        std::set<unsigned> samples,loads,writes;
        std::set<std::string> tags;
    };
    std::vector<Event> events;
    std::set<unsigned> histories;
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
    void history(id<MTLTexture> texture) {
        if (enabled && texture) histories.insert(key(texture));
    }
    void start(const char* name,Operation operation) {
        events.emplace_back();
        events.back().name=name;
        events.back().operation=operation;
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
        start(name,Operation::Render);
        for (unsigned i=0;i<3;++i) attachment(p.colorAttachments[i]);
        attachment(p.depthAttachment);
        attachment(p.stencilAttachment);
    }
    void transfer(const char* name,id<MTLTexture> src,id<MTLTexture> dst,Operation operation=Operation::Copy) {
        if (!enabled) return;
        start(name,operation);
        sample(src);
        write(dst);
    }
    // Build after recording, leaving the live command stream untouched.
    // Unknown initial contents are imports until the producer can declare
    // transient images explicitly.
    FramePlan plan() const {
        FramePlan graph;
        for (unsigned i=1;i<=ids.size();++i)
            graph.resource(FramePlan::Kind::Image,histories.count(i) ?
                FramePlan::Lifetime::History : FramePlan::Lifetime::Imported);
        for (const auto& event:events) {
            FramePlan::Description pass;
            pass.name=event.name;
            pass.operation=event.operation;
            pass.samples.assign(event.samples.begin(),event.samples.end());
            pass.loads.assign(event.loads.begin(),event.loads.end());
            pass.writes.assign(event.writes.begin(),event.writes.end());
            graph.append(pass);
        }
        return graph;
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
        const auto graph=plan();
        std::string edges;
        for (const auto& edge:graph.edges()) {
            using H=FramePlan::Hazard;
            const auto code=edge.hazard==H::RAW ? 'R' : edge.hazard==H::WAW ? 'W' :
                            edge.hazard==H::WAR ? 'A' : 'O';
            edges+=code;
            edges+=edge.source==FramePlan::external ? "-" : std::to_string(edge.source);
            edges+=","+std::to_string(edge.destination)+","+std::to_string(edge.before.resource)+
                   ","+std::to_string(edge.before.number)+";";
        }
        std::fprintf(stderr,"[FO2 PASS INVENTORY] frame=%llu race=%d count=%zu %s\n"
                     "[FO2 FRAME PLAN] frame=%llu count=%zu edges=%s\n",
                     (unsigned long long)frame,int(race),events.size(),row.c_str(),
                     (unsigned long long)frame,graph.passes().size(),edges.c_str());
        histories.clear();
        events.clear();
        ids.clear();
    }
};
