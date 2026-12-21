// Diagnostic only. Observe the existing encoder order without retaining
// textures, splitting encoders or introducing a GPU synchronization point.
struct PassInventory {
    const bool enabled=[] {
        const auto* value=std::getenv("FO2_PASS_INVENTORY");
        return value && !std::strcmp(value,"1");
    }();
    using Operation=FramePlan::Operation;
    struct PageUse {
        bool copied=false;
        std::set<unsigned> resources;
    };
    struct Event {
        Operation operation;
        std::string name;
        std::set<unsigned> samples,loads,writes;
        std::set<std::string> tags;
        std::set<unsigned> bufferReads;
        std::map<unsigned,PageUse> pages;
    };
    std::vector<Event> events;
    PassDeclarations declarations;
    using Life=FramePlan::Lifetime;
    using Texture=id<MTLTexture>;
    using Images=std::initializer_list<Texture>;
    std::unordered_map<const void*,unsigned> ids;

    unsigned key(Texture texture,Life life=Life::Imported) {
        // Views (including sRGB aliases) share the parent's storage.
        // Conservatively group all faces, levels and depth/stencil aspects.
        while (texture.parentTexture) texture=texture.parentTexture;
        auto [it,inserted]=ids.emplace((__bridge const void*)texture,0);
        if (inserted) it->second=declarations.image(life);
        return it->second;
    }
    struct BufferState {
        unsigned resource=0,page=0;
        bool dirty=false;
        UploadPageRanges ranges;
    };
    unsigned pageCount=0;
    std::unordered_map<const void*,BufferState> buffers;
    std::set<unsigned> uploads;
    unsigned inlineBlock=0;
    void checkout(id<MTLBuffer> buffer) {
        auto& state=buffers[(__bridge const void*)buffer];
        // A pooled page can return within this frame after a wait. The
        // barrier orders both lifetimes. Keep its ID for the 17.5 comparison.
        if (!state.page) state.page=++pageCount;
        state.ranges={};
        state.resource=0;
    }
    void copiedRange(id<MTLBuffer> buffer,size_t offset,size_t size) {
        if (!enabled) return;
        auto& state=buffers.at((__bridge const void*)buffer);
        state.ranges.append(offset,size,buffer.length);
        state.dirty=true;
    }
    void copied(id<MTLBuffer> buffer) {
        if (!enabled || !buffer) return;
        auto& state=buffers[(__bridge const void*)buffer];
        if (state.page) state={}; // new allocation at a recycled address
        state.dirty=true;
    }
    void consume(unsigned resource,const char* role) {
        declarations.input(resource);
        events.back().bufferReads.insert(resource);
        tag(role);
    }
    void bind(id<MTLBuffer> buffer,size_t offset,const char* role,size_t length=1) {
        if (!enabled || !buffer) return;
        auto& state=buffers[(__bridge const void*)buffer];
        if (state.page) {
            auto& use=events.back().pages[state.page];
            use.copied|=state.dirty;
            state.dirty=false;
            auto& resource=state.ranges.lookup(offset,length);
            if (!resource) {
                // Immutable slices first consumed together have the same
                // producer. Share its graph ID to keep the trace compact.
                if (!state.resource || !uploads.count(state.resource)) {
                    state.resource=declarations.buffer(Life::Transient);
                    uploads.insert(state.resource);
                }
                resource=state.resource;
            }
            use.resources.insert(resource);
            consume(resource,role);
            return;
        }
        if (!state.resource) state.resource=declarations.buffer(state.dirty ? Life::Transient : Life::Imported);
        if (state.dirty) {
            uploads.insert(state.resource);
            state.dirty=false;
        }
        consume(state.resource,role);
    }
    void constants() {
        // setBytes snapshots are immutable and private to this encoder.
        if (!enabled || inlineBlock) return;
        inlineBlock=declarations.buffer(Life::Transient);
        uploads.insert(inlineBlock);
        consume(inlineBlock,"inline");
    }
    void publish() {
        if (uploads.empty()) return;
        declarations.upload(uploads);
        Event upload{Operation::Upload,"cpu-upload",{},{},{},{},{},{}};
        upload.writes.swap(uploads);
        events.insert(events.end()-1,std::move(upload));
        inlineBlock=0;
    }
    void declare(const char* name,Images samples,Images writes,Images loads={},
                 Operation operation=Operation::Render,bool streaming=false) {
        publish();
        FramePlan::Description pass;
        pass.name=name;
        pass.operation=operation;
        for (auto t:samples) if (t) pass.samples.push_back(key(t));
        for (auto t:writes) if (t) pass.writes.push_back(key(t));
        for (auto t:loads) if (t) pass.loads.push_back(key(t));
        // Even fixed texture sets can receive inline constants at draw time.
        declarations.begin(std::move(pass),streaming || operation==Operation::Render);
    }
    void input(Texture t) {
        if (enabled && t) declarations.input(key(t));
    }
    void output(Texture t) {
        if (enabled && t) declarations.output(key(t));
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
        if (enabled && texture) key(texture,Life::History);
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
    // Composition can share an encoder with the overlay or HUD. Check
    // required accesses without rejecting other draws in that encoder.
    void composition(const char* role,Images inputs,Texture output=nil) {
        const auto& e=events.back();
        for (auto texture:inputs)
            if (!texture || !e.samples.count(key(texture)))
                throw std::logic_error(std::string("Missing composition input for ")+role);
        if (output && !e.writes.count(key(output)))
            throw std::logic_error(std::string("Missing composition output for ")+role);
        tag(role);
    }
    using PostImages=std::array<Texture,PostGraph::Count>;
    void verifyPost(const FramePlan::Pass& pass,const PostImages& slots) {
        // Compare the executable segment with the recorded Metal images
        // before the full-frame audit folds in per-encoder constant blocks.
        std::set<unsigned> samples,loads,writes;
        auto slot=[&](unsigned index) {
            if (!slots[index]) throw std::logic_error("Unbound post graph image in "+pass.name);
            return key(slots[index]);
        };
        for (auto read:pass.reads) {
            if (read.sampled) samples.insert(slot(read.version.resource));
            if (read.loaded) loads.insert(slot(read.version.resource));
        }
        for (auto write:pass.writes) writes.insert(slot(write.resource));
        const auto& e=events.back();
        if (e.name!=pass.name || e.operation!=pass.operation || e.samples!=samples ||
            e.loads!=loads || e.writes!=writes)
            throw std::logic_error("Post graph encoding mismatch in "+pass.name);
        tag("post-graph");
    }
    void finish(uint64_t frame,bool race) {
        publish();
        std::string row;
        for (auto& event:events) {
            if (!row.empty()) row+=';';
            row+=event.name;
            for (auto* values:{&event.samples,&event.loads,&event.writes}) {
                row+='|';
                for (auto id:*values) { row+=std::to_string(id); row+=','; }
            }
            row+='|';
            for (const auto& tag:event.tags) { row+=tag; row+=','; }
            if (!event.bufferReads.empty()) {
                row+='|';
                for (auto id:event.bufferReads) { row+=std::to_string(id); row+=','; }
                event.samples.insert(event.bufferReads.begin(),event.bufferReads.end());
                if (!event.pages.empty()) {
                    row+='|';
                    for (const auto& [page,use]:event.pages) {
                        row+=use.copied ? 'W' : 'R';
                        row+=std::to_string(page);
                        for (auto id:use.resources) row+=":"+std::to_string(id);
                        row+=',';
                    }
                }
            }
        }
        const auto& graph=declarations.seal();
        if (graph.passes().size()!=events.size()) throw std::logic_error("Frame pass count mismatch");
        for (size_t i=0;i<events.size();++i) {
            const auto& e=events[i];
            if (!PassDeclarations::matches(graph.passes()[i],e.name,e.operation,e.samples,e.loads,e.writes))
                throw std::logic_error("Resource mismatch in frame "+std::to_string(frame)+
                                       " pass "+std::to_string(i)+" "+e.name);
        }
        const auto schedule=FrameSchedule::build(graph);
        schedule.verify(graph);
        std::string order;
        for (const auto& wave:schedule.waves) {
            if (!order.empty()) order+='/';
            for (auto id:wave) {
                if (id!=wave.front()) order+=',';
                order+=std::to_string(id);
            }
        }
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
                     "[FO2 FRAME PLAN] frame=%llu count=%zu waves=%s edges=%s\n",
                     (unsigned long long)frame,int(race),events.size(),row.c_str(),
                     (unsigned long long)frame,graph.passes().size(),order.c_str(),edges.c_str());
        declarations={};
        events.clear();
        buffers.clear();
        pageCount=0;
        ids.clear();
    }
};
