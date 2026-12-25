bool fo2GroupState(fo2guest::GroupContext context,fo2render::StateUpdate update,uint32_t handle=0);
bool fo2BeginGroupPacket(fo2guest::GroupContext context);
void fo2EndGroupPacket();
void fo2GroupTraversal(fo2scene::MaterialTraversal traversal,uint32_t count);
bool fo2UploadGroupGeometry(uint32_t handle,uint32_t offset,const void* source,uint32_t bytes,bool discard);
// Producer-only bridge from a validated sorted group to the packed material
// and buffer queues. Resolve the whole group before changing any live state.
namespace {
struct PackedBinding {
    uint32_t wrapper=0,proxy=0;
    fo2guest::GroupContext context{};
    void requireCurrent() const {
        if (!fo2GroupCurrent(context)) throw GuestStop("Retired group context");
    }
    void pass(uint32_t index) {
        requireCurrent();
        fo2_bind_material(proxy,index);
        write32(wrapper+0x8c,index);
    }
    void end() {
        requireCurrent();
        write32(wrapper+0x8c,UINT32_MAX);
        fo2_restore_material(proxy);
        write32(0x8e5698,0);
        write32(0x8e569c,0);
    }
};

struct PackedGroup : PackedBinding {
    uint32_t setup=0;
    uint32_t textures[4]{};
    std::vector<fo2guest::GroupGeometry> geometry;

    std::vector<fo2guest::DriverPalette> palettes;
    // 5AD4DA updates a subrange of an existing mesh after a deformation.
    // Repeated entries share the dirty bit, so only the first draw uploads.
    void updateVertices(const fo2guest::GroupGeometry& g) {
        const auto flags=read32(g.object+8);
        if (!(flags&0x4000)) return;
        const auto out=g.update+48;
        if (!fo2UploadGroupGeometry(g.stream,g.updateOffset,ptr(g.vertexData,g.vertexBytes),g.vertexBytes,false))
            throw GuestStop("Group deformation rejected");
        write32(out,0);
        write32(out+12,g.vertexBytes);
        *static_cast<uint8_t*>(ptr(g.update+32,1))=0;
        write32(g.object+8,flags&~0x4000u);
    }
    uint32_t vertexRing=0,indexRing=0;
    bool ringReady(uint32_t ring,bool index,uint32_t bytes) {
        const auto size=index ? 56u : 64u;
        return ring && ring<=UINT32_MAX-(size-1) && memory->writable(ring,size) &&
               read32(ring)==(index ? 0x67dad8u : 0x67dae8u) &&
               read32(ring+(index ? 28 : 36)) && bytes<=read32(ring+size-12) &&
               read32(ring+8)<=read32(ring+size-12) &&
               !read32(ring+size-16) && (read32(ring+size-24)&0x200);
    }
    void upload(uint32_t ring,bool index,const void* data,uint32_t bytes,uint32_t stride,
                uint32_t format,uint32_t& handle,uint32_t& first) {
        requireCurrent();
        const uint32_t tail=ring+(index ? 40 : 48);
        handle=read32(tail-12);
        fo2guest::GroupRing cursor{read32(ring+8)};
        const auto capacity=read32(tail+4);
        if (!cursor.reserve(capacity,index ? 2 : read32(ring+28),stride,bytes))
            throw GuestStop("Invalid group upload range");
        if (!index) {
            write32(ring+24,format);
            write32(ring+28,stride);
            write32(tail+8,capacity/stride);
        }
        if (!fo2UploadGroupGeometry(handle,cursor.offset,data,bytes,cursor.offset==0))
            throw GuestStop("Group upload rejected");
        first=cursor.first;
        write32(tail,0);
        write32(tail+12,bytes);
        write32(ring+8,cursor.offset+bytes);
        write32(ring+12,first+bytes/stride);
        write32(ring+16,cursor.remaining-bytes);
        write32(ring+20,cursor.available-bytes/stride);
        *static_cast<uint8_t*>(ptr(tail-16,1))=0;
    }
    const char* prepareMaterial(uint32_t m,bool driver,uint32_t count,bool allowDefault=false) {
        context=fo2GroupContext();
        if (!context || !m || m>UINT32_MAX-147 || !memory->readable(m,148)) return "material";
        wrapper=read32(m+16);
        // 005AB710 resolves an omitted effect through renderer slot 15.
        if (!wrapper && allowDefault) {
            const auto renderer=read32(0x8da718);
            if (!renderer || renderer>UINT32_MAX-0x26b ||
                !readSceneGuest(renderer+0x22c+15*4,&wrapper,4)) return "default effect";
        }
        if (!wrapper || wrapper>UINT32_MAX-143 || !memory->writable(wrapper,144)) return "wrapper";
        const auto table=read32(wrapper);
        if (!table || table>UINT32_MAX-19 || !memory->readable(table,20)) return "table";
        setup=read32(table+4);
        const auto draw=read32(table+16);
        if (read32(table+8)!=0x5b1650 || read32(table+12)!=0x5b1090 ||
            !(((setup==0x5ace80 || setup==0x5b18e0) && draw==0x5acf00) ||
              (setup==0x5b1040 && draw==0x5b10c0) ||
              (setup==0x5b1610 && draw==0x5b1690))) return "variant";
        if (driver!=(setup==0x5b1610)) return "palette";
        if (driver) {
            if (read32(m+140)!=26 || read32(m+144)!=17 || count>128) return "driver";
            palettes.resize(count);
        }
        if ((read32(wrapper+0x50)&0x70) || (read32(m+0x68)&0x80) || read32(m+20)>15)
            return "parameters";
        proxy=read32(wrapper+0x54);
        auto it=gameMaterials.find(proxy);
        if (it==gameMaterials.end() || it->second.active) return "proxy";
        for (unsigned i=0;i<4;++i) {
            uint32_t tex=read32(m+i*4);
            if (tex && (tex>UINT32_MAX-83 || !memory->readable(tex+80,4))) return "texture";
            textures[i]=tex ? read32(tex+80) : 0;
        }
        return nullptr;
    }
    const char* prepareBuffers(const fo2guest::GroupGeometry& g) {
        if (g.update) {
            if (!memory->writable(g.update,64) || read32(g.update)!=0x67dae8 ||
                (read32(g.update+40)&0x200) || read32(g.update+48) ||
                g.updateOffset+g.vertexBytes>read32(g.update+52) ||
                !memory->readable(g.vertexData,g.vertexBytes) || !memory->writable(g.object+8,4))
                return "update";
        } else if (g.vertexData) {
            const auto list=read32(0x8e5e10);
            if (!list || !memory->readable(list,4)) return "stream";
            vertexRing=read32(list);
            if (!memory->readable(g.vertexData,g.vertexBytes) || !memory->writable(g.object+8,4) ||
                !ringReady(vertexRing,false,g.vertexBytes)) return "vertices";
        }
        if (g.indexData) {
            indexRing=read32(0x8da77c);
            if (!memory->readable(g.indexData,g.indexBytes) ||
                !ringReady(indexRing,true,g.indexBytes)) return "indices";
        }
        return nullptr;
    }
    const char* prepare(const fo2scene::Frame& frame,uint32_t q,bool twoPass,const uint32_t* cursor) {
        uint32_t world;
        if (!parallelGuest || !fo2scene::live() || offcameraFrame.busy ||
            !fo2guest::groupStart(frame,q,twoPass,readSceneGuest,cursor,world)) return "group";

        const auto batch=frame.batches.back();
        const auto m=batch.material;
        if (auto reason=prepareMaterial(m,batch.bucket==17,batch.count)) return reason;
        const auto& material=gameMaterials.at(proxy);
        const float* clipW=nullptr;
        if (!fo2GroupBindings(context,read32(wrapper+0x84),material.textures,textures,clipW))
            return "bindings";
        // Preview the first traversal in submission order. The return pass
        // starts at the same end key and reuses the same object transforms.
        bool identity=read32(0x69be14)!=0;
        bool dirty=setup==0x5b1040 || read32(0x8e5df4);
        uint32_t matrix=0x8e5e80;
        fo2guest::EffectRegisters bank;
        geometry.resize(batch.count);
        for (unsigned n=0;n<batch.count;++n) {
            const unsigned i=twoPass ? batch.count-1-n : n;
            auto& g=geometry[i];
            if (!g.prepare(frame.instances[batch.first+i].object,readSceneGuest)) return "geometry";
            if (batch.bucket==17 && (read32(g.object)!=m || !memory->writable(g.object+4,4) ||
                !palettes[i].prepare(frame.instances[batch.first+i].transformKey,readSceneGuest))) return "pose";
            if (auto reason=prepareBuffers(g)) return reason;
            if (setup==0x5b1040 && g.tint && !memory->readable(g.tint,16)) return "tint";
            if (!fo2GroupBuffer(g.stream ? g.stream : read32(vertexRing+36),false,g.updateOffset,
                                g.stream ? g.vertexBytes : read32(vertexRing+52))) return "vertex binding";
            if (g.range.indexed && !fo2GroupBuffer(g.indices ? g.indices : read32(indexRing+28),true,0,
                                                  g.indices ? 0 : read32(indexRing+44))) return "index binding";
            const auto key=frame.instances[batch.first+i].transformKey;
            if (batch.bucket!=17 && world!=key) {
                world=key;
                if (key || !identity) {
                    identity=!key;
                    matrix=key ? key : 0x8e5e40;
                    dirty=true;
                }
            }
            if (dirty) {
                if (!bank.prepareTransforms([&](uint32_t address,void* out,size_t size) {
                    return readSceneGuest(address==0x8e5e80 ? matrix : address,out,size);
                })) return "transform";
                clipW=bank.data.data()+12;
                dirty=false;
            }
            auto range=g.range;
            range.program=material.program;
            if (!fo2guest::acceptsRange(range,g.stride,clipW)) return "range";
        }
        return nullptr;
    }
    using Field=fo2render::StateField;
    void state(fo2render::StateUpdate update,uint32_t handle=0) const {
        if (!fo2GroupState(context,update,handle)) throw GuestStop("Group state rejected");
    }
    void cached(uint32_t address,unsigned index,uint32_t value) const {
        if (read32(address)==value) return;
        state({Field::Raster,0,index,value});
        write32(address,value);
    }
    uint32_t begin(uint32_t m) {
        return begin(m,read32(m+20),read32(m+24),read32(m+104));
    }
    uint32_t begin(uint32_t m,uint32_t blend,uint32_t threshold,uint32_t flags) {
        requireCurrent();
        if (setup==0x5b1040) write32(0x8e5df4,1);
        // 5ACF70 mirrors the renderer's scalar and sampler state.
        if (blend) {
            cached(0x8e5670,19,read32(0x69be60+blend*8));
            cached(0x8e5674,20,read32(0x69be64+blend*8));
        }
        cached(0x8e5664,15,flags&64);
        if (flags&64) cached(0x8e5668,24,threshold);
        cached(0x8e566c,27,blend!=0);
        cached(0x8e5678,14,(flags&2) ? 0 : read32(0x8e56b0));
        cached(0x8e5680,23,read32(0x8e56b8));
        cached(0x8e567c,22,(flags&1) ? 1 : read32(0x8e56b4));
        const auto changed=read32(0x8e5688)^flags;
        for (unsigned i=0;i<4;++i) {
            const auto bit=4u<<i;
            if (changed&bit) state({Field::Sampler,i/2,1+i%2,(flags&bit) ? 3u : 1u});
        }
        write32(0x8e5688,flags);
        write32(0x8e569c,m);
        write32(0x8e5698,wrapper);
        fo2_material_textures(proxy,textures[0],textures[1],textures[2],textures[3]);
        for (unsigned i=0;i<4;++i) write32(wrapper+0x58+4*i,textures[i]);
        const auto decl=read32(wrapper+0x84);
        // The producer checks storage identity and recording state, not the recycled key.
        state({Field::Declaration},decl);
        write32(0x8da7b8,decl);
        write32(0x8da7bc,read32(wrapper+0x88));
        if (setup!=0x5b1040 && setup!=0x5b1610 && submitGameRegisters(0,false,true)<=1)
            throw GuestStop("Group vector rejected");
        fo2_capture_material(proxy);
        if (setup==0x5b18e0) {
            std::memcpy(ptr(0x8e5b70,48),ptr(0x8e83e0,48),48);
            state({Field::VertexFloat,64,0,3,nullptr,ptr(0x8e5b70,48)});
        }
        return 1;
    }
    void draw(uint32_t index,const fo2scene::Instance& item) {
        requireCurrent();
        auto& g=geometry[index];
        if (setup==0x5b1610) {
            write32(g.object+4,item.transformKey);
            if (!fo2QueueDriverPalette(context,palettes[index])) throw GuestStop("Driver palette rejected");
        }
        if (setup==0x5b1040 || setup==0x5b1610) {
            if (setup==0x5b1040 && g.tint) state({Field::VertexFloat,32,0,1,nullptr,ptr(g.tint,16)});
            const auto key=item.flags&0xffff0000u;
            if (read32(0x8e5df8) || key!=read32(0x8e5dfc)) {
                if (submitMaterialRegisters(key,true)<=1) throw GuestStop("Group lighting rejected");
                write32(0x8e5dfc,key);
                write32(0x8e5df8,0);
            }
        }
        applyMeshState();
        submitGeometry(g,setup==0x5b1610 ? &palettes[index] : nullptr);
    }
    void applyMeshState() {
        requireCurrent();
        if (read32(0x8e5df4)) {
            write32(0x8e5df4,0);
            write32(0x8e5e04,0);
            fo2guest::EffectRegisters bank;
            if (!bank.prepareTransforms(readSceneGuest) || submitGroupRows(bank)<=1)
                throw GuestStop("Group transform rejected");
        }
        cached(0x8e5684,25,read32(0x8e56bc));
        cached(0x8e5680,23,read32(0x8e56b8));
    }
    void bindGeometry(const fo2guest::GroupGeometry& g) {
        if (read32(0x8da7ac)!=g.stream || read32(0x8da7b0)!=g.stride) {
            if (!bindGroupBuffer(context,0,g.stream,g.stride)) throw GuestStop("Group stream rejected");
            write32(0x8da7ac,g.stream);
            write32(0x8da7b0,g.stride);
        }
        if (g.indices && read32(0x8da7c0)!=g.indices) {
            if (!bindGroupBuffer(context,1,g.indices,0)) throw GuestStop("Group indices rejected");
            write32(0x8da7c0,g.indices);
        }
    }
    void submitGeometry(fo2guest::GroupGeometry& g,const fo2guest::DriverPalette* palette=nullptr) {
        requireCurrent();
        auto r=g.range;
        if (g.update) updateVertices(g);
        else if (g.vertexData) {
            uint32_t base;
            upload(vertexRing,false,ptr(g.vertexData,g.vertexBytes),g.vertexBytes,g.stride,g.format,g.stream,base);
            write32(g.object+8,read32(g.object+8)&~0x4000u);
            if (r.indexed) r.base=base;
            else r.start=base;
        }
        if (g.indexData) upload(indexRing,true,ptr(g.indexData,g.indexBytes),g.indexBytes,2,0,g.indices,r.start);
        bindGeometry(g);
        const bool accepted=submitMaterialRange(context,r.indexed,r.strip ? 5 : 4,r.start,r.triangles,r.base,r.minimum,r.vertices,palette);
        if (!accepted) throw GuestStop("Group range rejected");
    }
    void traversal(fo2scene::MaterialTraversal order,uint32_t count) {
        fo2GroupTraversal(order,count);
    }
    void depth(uint32_t mode) { setSceneDepth(mode); }
    void world(uint32_t key) { setSceneWorld(key); }
};
}
static bool submitNativeGroup(const fo2scene::Frame& frame,uint32_t q,bool twoPass,bool& started,uint32_t* cursor,const char*& failure) {
    FO2_PIPE_SCOPE(NativeGroup);
#ifdef FO2_GLES2
    if (fo2host::repeat::enabled()) ++fo2host::repeat::game().groups;
#endif
    failure="disabled";
    if (!directStateEnabled() || !effectEvalMode() || !graphicsShortcutsEnabled()) return false;
    static thread_local PackedGroup group;
    const auto reason=group.prepare(frame,q,twoPass,cursor);
    failure=reason ? reason : "group";
    auto* audit=fo2guest::sceneAudit();
    if (reason) {
        if (audit && audit->active) ++audit->submissions[{audit->slot,reason}];
        return false;
    }
    auto write=[](uint32_t a,uint32_t v){write32(a,v);};
    // A disabled compact queue can still submit singles. A retired
    // context must decline before the visitor changes engine state.
    if (!fo2GroupCurrent(group.context)) {
        failure="context";
        return false;
    }
    started=true;
    const bool packet=fo2BeginGroupPacket(group.context);
    bool submitted;
    try {
        submitted=twoPass
            ? fo2guest::visitMaterialGroup<true>(frame,q,readSceneGuest,write,group,cursor)
            : fo2guest::visitMaterialGroup<false>(frame,q,readSceneGuest,write,group,cursor);
    } catch (...) {
        // Already emitted writes cannot be replayed via the original loop.
        if (packet) fo2EndGroupPacket();
        throw;
    }
    if (packet) fo2EndGroupPacket();
    if (audit && audit->active) ++audit->submissions[{audit->slot,submitted ? "native" : "group"}];
    started=submitted;
    return submitted;
}


namespace {
struct FoliageBatch {
    struct Entry { uint32_t key,mesh,instance,alpha; };
    std::vector<Entry> sorted;
    void prepare(const fo2guest::SceneBucket& records) {
        sorted.clear();
        sorted.reserve(records.size());
        for (size_t i=0;i<records.size();++i) {
            const auto r=records[i];
            sorted.push_back({fo2guest::SceneSort::depthKey(r[2]),r[0],r[1],r[3]});
        }
        std::stable_sort(sorted.begin(),sorted.end(),[](const Entry& a,const Entry& b){return a.key>b.key;});
    }
    void expand(size_t first,size_t count,fo2scene::BillboardRight right,
                std::vector<fo2scene::BillboardQuad>& quads) const {
        quads.clear();
        for (size_t i=first;i<first+count;++i) {
            const auto& e=sorted[i];
            uint32_t mesh[12],colors;
            fo2scene::FoliageTransform pose;
            if (!readSceneGuest(e.mesh,mesh,sizeof mesh) || !e.instance || e.instance>UINT32_MAX-0x6b ||
                !readSceneGuest(e.instance+16,&pose,sizeof pose) || !readSceneGuest(e.instance+0x68,&colors,4))
                throw GuestStop("Invalid foliage instance");
            const auto n=mesh[6]>>16;
            if (!n || (mesh[6]&65535)!=4*n || n>UINT16_MAX/6-quads.size() ||
                !viewSceneGuest(mesh[11],n*sizeof(fo2scene::Billboard)) || !viewSceneGuest(colors,n*4))
                throw GuestStop("Invalid foliage geometry");
            for (uint32_t j=0;j<n;++j) {
                fo2scene::Billboard local;
                std::memcpy(&local,ptr(mesh[11]+j*sizeof local,sizeof local),sizeof local);
                quads.push_back(fo2scene::foliageQuad(local,pose,right,read32(colors+j*4),e.alpha));
            }
        }
    }
};
}
// The guest still owns the queue descriptor and material handles. Neither
// the temporary mesh at 69D314 nor a guest buffer lock is needed here.
static void submitBillboards(fo2guest::PrimaryQueueAudit::TreeInput& tree,uint32_t material) {
    const bool detail=tree.slot<15;
    if (!tree.records || tree.records->empty() || (!detail && tree.records->size()>UINT16_MAX/6))
        throw GuestStop("Invalid native billboard batch");
    const auto count=uint32_t(tree.records->size());
    static thread_local PackedGroup group;
    if (auto reason=group.prepareMaterial(material,false,1))
        throw GuestStop(std::string("Billboard material rejected: ")+reason);
    const auto list=read32(0x8e5e10),indices=read32(0x8da780);
    uint32_t ring=0,indexHandle=0;
    if (!readSceneGuest(list,&ring,4) ||
        !indices || indices>UINT32_MAX-31 || !readSceneGuest(indices+28,&indexHandle,4) || !indexHandle)
        throw GuestStop("Billboard buffers unavailable");

    float forward[3];
    if (!readSceneGuest(0x8e5ee0,forward,sizeof forward)) throw GuestStop("Missing billboard camera");
    const auto right=fo2scene::billboardRight(forward[0],forward[2]);
    static thread_local std::vector<fo2scene::BillboardQuad> quads;
    const auto passes=fo2scene::billboardPasses(read32(material+20),read32(material+24),read32(material+104));
    group.geometry.resize(1);
    auto& mesh=group.geometry.front();
    mesh={};
    mesh.stride=sizeof(fo2scene::BillboardVertex);
    mesh.indices=indexHandle;
    setSceneWorld(0);
    auto submit=[&](uint32_t records) {
        const auto n=uint32_t(quads.size());
        const uint32_t bytes=n*sizeof(fo2scene::BillboardQuad);
        if (!group.ringReady(ring,false,bytes)) throw GuestStop("Invalid foliage upload range");
        uint32_t base;
        group.upload(ring,false,quads.data(),bytes,mesh.stride,0x142,mesh.stream,base);
        mesh.range={1,0,0,n*2,int32_t(base),0,n*4};
        auto submitPass=[&](const fo2scene::BillboardPass& pass) {
            group.depth(pass.depth);
            group.begin(material,pass.blend,pass.threshold,pass.flags);
            group.pass(0);
            group.draw(0,{});
            group.end();
        };
#ifdef FO2_GLES2
        // One depth-writing cutout instead of resubmitting the same geometry
        // to blend soft edges. Preserve coverage down to half opacity.
        if (fo2render::gles2::singlePassFoliage.load(std::memory_order_relaxed)) {
            auto solid=passes.front();
            solid.threshold=128;
            submitPass(solid);
            fo2render::gles2::savedFoliageQuads.fetch_add(n,std::memory_order_relaxed);
        } else
#endif
        for (const auto& pass:passes) submitPass(pass);
        tree.submitted+=records;
        if (auto* audit=fo2guest::sceneAudit(); audit && audit->active) {
            auto& counters=audit->dependencies;
            if (detail) {
                counters.detailRecords+=records;
                counters.detailQuads+=n;
                ++counters.detailBatches;
            } else counters.quads+=n;
        }
    };
    if (detail) {
        static thread_local FoliageBatch foliage;
        foliage.prepare(*tree.records);
        // Sort the entire sequence before splitting. Both passes of each
        // batch must finish before the next ring reservation.
        for (uint32_t first=0;first<count;first+=64) {
            const auto records=std::min(64u,count-first);
            foliage.expand(first,records,right,quads);
            submit(records);
        }
    } else {
        static thread_local fo2scene::BillboardBatch batch;
        batch.entries.clear();
        batch.entries.reserve(count);
        for (size_t i=0;i<count;++i) {
            const auto record=(*tree.records)[i];
            fo2scene::Billboard mesh;
            if (!readSceneGuest(record[0],&mesh,sizeof mesh)) throw GuestStop("Invalid billboard mesh");
            batch.entries.push_back({fo2guest::SceneSort::depthKey(record[2]),record[3],mesh});
        }
        batch.sort();
        quads.clear();
        quads.reserve(count);
        for (const auto& entry:batch.entries)
            quads.push_back(fo2scene::billboardQuad(entry.mesh,right.x,right.z,entry.alpha));
        submit(count);
    }
    group.depth(4);
}

// These calls arrive outside the sorted groups. Keep the original material
// boundaries and primitive order. Decline only before the first state change.
struct StandaloneAudit {
    fo2guest::SceneLoopAudit* audit=fo2guest::sceneAudit();
    unsigned previous=0;
    explicit StandaloneAudit(unsigned slot) {
        if (audit) { previous=audit->slot; audit->slot=slot; }
    }
    ~StandaloneAudit() { if (audit) audit->slot=previous; }
};
static bool standaloneSceneDraw() {
    return SceneQueues::nativeRace() && trackAudit.primary.owned && parallelGuest &&
           fo2scene::live() && directStateEnabled() &&
           effectEvalMode()!=0 && graphicsShortcutsEnabled();
}

// Store only the validated binding across producer calls. A planned pass
// must not take ownership of a material opened by a compatibility callback.
namespace {
struct MeshMaterial : PackedBinding {
    bool selected=false,planned=false;
};
thread_local MeshMaterial meshMaterial;
}

static bool prepareStandaloneMesh(PackedGroup& group,fo2guest::GroupGeometry& mesh,
                                  uint32_t wrapper,uint32_t object) {
    return group.context && mesh.prepare(object,readSceneGuest,true) &&
           (mesh.stride!=16 || fo2guest::wrapperProgram(readSceneGuest,wrapper)==fo2scene::GroupProgram::Water) &&
           !group.prepareBuffers(mesh);
}

static bool prepareStandaloneMaterial(PackedGroup& group,uint32_t renderer,uint32_t material) {
    if (!standaloneSceneDraw() || !renderer || renderer!=read32(0x8da718) ||
        meshMaterial.wrapper || read32(0x8e5698)) return false;
    if (auto* audit=fo2guest::sceneAudit(); audit && audit->active) ++audit->dependencies.meshInputs;
    // Lit and skinned wrappers have different draw callbacks.
    return !group.prepareMaterial(material,false,1,true) && group.setup!=0x5b1040;
}

static uint32_t beginStandalone(PackedGroup& group,uint32_t material,bool planned) {
    const auto passes=group.begin(material);
    meshMaterial={static_cast<const PackedBinding&>(group),false,planned};
    if (auto* audit=fo2guest::sceneAudit(); audit && audit->active) {
        ++audit->dependencies.meshBegins;
        if (planned) ++audit->dependencies.plannedBegins;
    }
    return passes;
}

extern "C" uint32_t fo2_mesh_begin(uint32_t renderer,uint32_t material) {
    PackedGroup group;
    return prepareStandaloneMaterial(group,renderer,material) ? beginStandalone(group,material,false) : 0;
}

extern "C" int fo2_mesh_pass(uint32_t index) {
    if (!meshMaterial.wrapper) return 0;
    if (read32(0x8e5698)!=meshMaterial.wrapper || index)
        throw GuestStop("Invalid standalone material pass");
    meshMaterial.pass(index);
    meshMaterial.selected=true;
    return 1;
}

extern "C" int fo2_mesh_end() {
    if (!meshMaterial.wrapper) return 0;
    if (read32(0x8e5698)!=meshMaterial.wrapper) throw GuestStop("Lost standalone material");
    meshMaterial.end();
    meshMaterial={};
    if (auto* audit=fo2guest::sceneAudit(); audit && audit->active) ++audit->dependencies.meshEnds;
    return 1;
}

static uint32_t submitStandalone(PackedGroup& group,fo2guest::GroupGeometry& mesh,bool planned) {
    StandaloneAudit scope(23);
    group.applyMeshState();
    group.submitGeometry(mesh);
    if (auto* audit=scope.audit; audit && audit->active && meshMaterial.selected) {
        ++audit->dependencies.meshDraws;
        if (planned) ++audit->dependencies.plannedDraws;
    }
    return fo2GroupCurrent(group.context);
}

static uint32_t drawStandalone(uint32_t wrapper,uint32_t object,bool planned) {
    if (!standaloneSceneDraw() || !wrapper || wrapper!=read32(0x8e5698)) return 0;
    if (meshMaterial.wrapper && (!meshMaterial.selected || meshMaterial.wrapper!=wrapper))
        throw GuestStop("Standalone mesh outside selected pass");
    PackedGroup group;
    group.context=meshMaterial.wrapper ? meshMaterial.context : fo2GroupContext();
    if (meshMaterial.wrapper) group.requireCurrent();
    fo2guest::GroupGeometry mesh;
    return prepareStandaloneMesh(group,mesh,wrapper,object) ? submitStandalone(group,mesh,planned) : 0;
}

extern "C" uint32_t fo2_scene_mesh(uint32_t wrapper,uint32_t object) {
    return drawStandalone(wrapper,object,false);
}

// Streaming effects keep the binding open across geometry writes. Supported
// standalone wrappers have exactly one pass, including empty batches.
extern "C" int fo2_effect_open(uint32_t renderer,uint32_t material) {
    // The race map requests the masked effect before it writes the quad.
    if (auto* audit=fo2guest::sceneAudit(); audit && audit->active) {
        uint32_t effect=0;
        if (material && material<=UINT32_MAX-19 && readSceneGuest(material+16,&effect,4) &&
            fo2guest::wrapperProgram(readSceneGuest,effect)==fo2scene::GroupProgram::Masked)
            ++audit->mapInputs;
    }
    PackedGroup group;
    if (!prepareStandaloneMaterial(group,renderer,material)) return 0;
    beginStandalone(group,material,true);
    return fo2_mesh_pass(0);
}

extern "C" uint32_t fo2_effect_draw(uint32_t object) {
    return meshMaterial.planned ? drawStandalone(meshMaterial.wrapper,object,true) : 0;
}

extern "C" int fo2_effect_close() {
    if (!meshMaterial.planned) return 0;
    fo2_mesh_end();
    if (auto* audit=fo2guest::sceneAudit(); audit && audit->active) ++audit->dependencies.plannedEnds;
    return 1;
}

// Validate the entire contiguous pass before changing any renderer state.
// A declined call can then safely execute the original sequence once.
extern "C" int fo2_effect_single(uint32_t renderer,uint32_t material,uint32_t object,int resetWorld) {
    PackedGroup group;
    fo2guest::GroupGeometry mesh;
    if (!prepareStandaloneMaterial(group,renderer,material) ||
        !prepareStandaloneMesh(group,mesh,group.wrapper,object)) return 0;
    beginStandalone(group,material,true);
    fo2_mesh_pass(0);
    if (resetWorld) setSceneWorld(0);
    submitStandalone(group,mesh,true);
    return fo2_effect_close();
}

#include "../scene/overlay_batch.h"
namespace {
struct PendingOverlay {
    fo2scene::OverlayBatch batch;
    uint32_t renderer=0,material=0;
};
thread_local PendingOverlay pendingOverlay;

bool submitOverlay(uint32_t renderer,uint32_t material,const void* source,uint32_t quads) {
    // Count requests before validation, including any that take the old path.
    if (auto* audit=fo2guest::sceneAudit(); audit && audit->active) {
        ++audit->dependencies.overlayInputs;
        uint32_t effect=0,flare=0;
        if (material && material<=UINT32_MAX-19 && readSceneGuest(material+16,&effect,4) && effect &&
            renderer<=UINT32_MAX-0x28b && readSceneGuest(renderer+0x22c+23*4,&flare,4) && effect==flare) {
            ++audit->dependencies.flareInputs;
            audit->flareQuads+=quads;
        }
    }
    PackedGroup group;
    if (group.prepareMaterial(material,false,1,true) || group.setup==0x5b1040) return 0;

    // 005AB5D0 flushes at most 256 XYZ/diffuse/UV quads (FVF 0x142).
    // Validate the entire batch before advancing the shared vertex ring.
    if (!quads || quads>fo2scene::OverlayBatch::capacity) return false;
    const auto vertices=quads*4, bytes=vertices*24;
    const auto indices=read32(0x8da780);
    fo2guest::GroupGeometry mesh;
    mesh.stride=24;
    uint32_t ring=0,base=0;
    if (!readSceneGuest(read32(0x8e5e10),&ring,4) || !group.ringReady(ring,false,bytes) ||
        !indices || indices>UINT32_MAX-31 || !readSceneGuest(indices+28,&mesh.indices,4) ||
        !mesh.indices) return 0;

    StandaloneAudit scope(22);
    group.upload(ring,false,source,bytes,mesh.stride,0x142,mesh.stream,base);
    group.bindGeometry(mesh);
    // Renderer slot 0x8c is 00546E20 (ret 4) for the table checked above.
    const auto passes=group.begin(material);
    for (uint32_t i=0;i<passes;++i) {
        group.pass(i);
        if (!submitMaterialRange(group.context,1,4,0,vertices/2,base,0,vertices,nullptr))
            throw GuestStop("Overlay range rejected");
    }
    if (auto* audit=scope.audit; audit && audit->active) {
        ++audit->dependencies.overlayUploads;
        audit->dependencies.overlayQuads+=quads;
    }
    group.end();
    return true;
}

bool sendOverlay(const fo2scene::OverlayBatch::Quad* source,uint32_t quads) {
    auto& p=pendingOverlay;
    return standaloneSceneDraw() && submitOverlay(p.renderer,p.material,source,quads);
}

// Only a declined batch needs the original storage. The next lifted
// instruction checks the count and performs the usual flush or append.
void handBackOverlay() {
    auto& p=pendingOverlay;
    const auto dest=read32(p.renderer+0x1a8);
    const auto bytes=p.batch.count*sizeof(fo2scene::OverlayBatch::Quad);
    if (!dest || dest>UINT32_MAX-bytes || !memory->writable(dest,bytes) ||
        read32(0x8da44c) || read32(0x8da448)!=p.material)
        throw GuestStop("Cannot restore pending overlay");
    std::memcpy(ptr(dest,bytes),p.batch.data.data(),bytes);
    write32(0x8da450,dest+bytes);
    write32(0x8da44c,p.batch.count);
    p.batch.count=0;
}
}

// Once per invocation of the game's flare producer, independent of batching.
extern "C" void fo2_flare_decision(uint32_t stage,uint32_t expected,uint32_t count,uint32_t peak,uint32_t bright) {
    if (auto* audit=fo2guest::sceneAudit(); audit && audit->active)
        audit->flareDecision(stage,expected,count,peak,bright);
}

extern "C" void fo2_overlay_flush() {
    if (!pendingOverlay.batch.flush(sendOverlay)) handBackOverlay();
}

extern "C" uint32_t fo2_overlay_append(uint32_t renderer,uint32_t input,uint32_t rect) {
    auto& p=pendingOverlay;
    if (!standaloneSceneDraw() || !fo2scene::materialRoutes().overlays ||
        !renderer || renderer!=read32(0x8da718) || renderer>UINT32_MAX-0x1ab ||
        read32(renderer)!=0x67d560 || read32(0x8da44c)) {
        if (p.batch.count) handBackOverlay();
        return 0;
    }
    const auto material=read32(0x8da448);
    if (p.batch.count && (p.renderer!=renderer || p.material!=material))
        throw GuestStop("Missing overlay boundary");
    p.renderer=renderer;
    p.material=material;
    fo2scene::OverlayBatch::Quad quad;
    if (rect) {
        fo2scene::OverlayBatch::Rect r;
        if (!readSceneGuest(input,r.data(),sizeof r)) throw GuestStop("Invalid overlay rectangle");
        quad=fo2scene::OverlayBatch::expand(r);
    } else if (!readSceneGuest(input,quad.data(),sizeof quad)) throw GuestStop("Invalid overlay quad");
    if (!p.batch.append(quad,sendOverlay)) {
        handBackOverlay();
        return 0;
    }
    if (auto* audit=fo2guest::sceneAudit(); audit && audit->active)
        ++(rect ? audit->dependencies.overlayRects : audit->dependencies.overlayRaw);
    return p.batch.count;
}
