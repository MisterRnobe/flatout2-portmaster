#include "scene_loop_audit.h"
// Runs on the producer only. Only bypass the guest pass loop after queue publication.
extern "C" {
int fo2_scene_capture=[] {
#ifdef FO2_NATIVE_ONLY
    // live() caches its first result before the iOS host enters main.
    setenv("FO2_NATIVE_SCENE","1",0);
    setenv("FO2_SCENE_HDR","1",0);
#endif
    const char* mode=std::getenv("FO2_SCENE_CAPTURE");
    return int(fo2scene::live() || (mode && !std::strcmp(mode,"1")));
}();
}
static thread_local fo2scene::GroupProgram sceneGroupProgram=fo2scene::GroupProgram::Unknown;
extern "C" uint32_t fo2_exchange_material(uint32_t key) {
    auto previous=static_cast<uint32_t>(sceneGroupProgram);
    if (auto* audit=fo2guest::sceneAudit()) {
        previous=audit->exchange(key,previous);
        key&=0xffffu;
    }
    sceneGroupProgram=static_cast<fo2scene::GroupProgram>(key);
    return previous;
}
static const void* viewSceneGuest(uint32_t a,size_t n) {
    if (!a || !memory || !n || n-1>UINT32_MAX-a || !memory->readable(a,n)) return nullptr;
    return ptr(a,n);
}
static bool readSceneGuest(uint32_t a, void* dst, size_t n) {
    auto* data=viewSceneGuest(a,n);
    if (!data) return false;
    std::memcpy(dst,data,n);
    return true;
}
#include "scene_queue_mode.h"
#include "scene_sort.inc"
#include "auxiliary_view.h"
static thread_local fo2guest::NodeMirror nodeMirror;
static thread_local fo2guest::TrackAudit trackAudit;
static thread_local fo2guest::SceneVisibility visibility;
static thread_local fo2guest::AuxiliaryView auxiliaryView{visibility};
extern "C" {
// Lifted sites use this gate for both native production and comparison.
int fo2_mirror_nodes=fo2guest::sceneQueueMode()!=fo2guest::SceneQueueMode::Original;
static int invalidVisibility() {
    auto& v=visibility;
    v.active=false;
    ++v.invalid;
    if (v.owned) throw GuestStop("Invalid native visibility traversal");
    return 0;
}
int fo2_camera_prepare(uint32_t context,uint32_t camera) {
    auto& v=visibility;
    if (!nodeMirror.queues || camera!=nodeMirror.camera || v.descriptor!=context+0x1a8) return 0;
    v.owned=trackAudit.primary.owned;
    if (!v.prepare(readSceneGuest,context,camera,nodeMirror.view.camera)) return invalidVisibility();
    if (!v.owned) return 0;
    // Leave the shared list empty for this view, as in native dispatch.
    write32(v.descriptor,read32(v.descriptor+4));
    return 1;
}
void fo2_camera_check(uint32_t camera,uint32_t world,uint32_t stack,uint32_t stage) {
    auto& v=visibility;
    if (!v.prepared || v.owned || camera!=nodeMirror.camera || world!=v.world) return;
    if (!stage) {
        v.check(stack,v.camera.view,"view");
        v.check(stack+64,v.camera.projection,"projection");
        ++v.matrices;
    } else {
        v.check(stack,v.camera.clip,"clip");
        v.check(world+0x70,v.camera.planes,"planes");
        v.check(world+0xd0,v.camera.absolute,"absolute");
        ++v.frusta;
    }
}
static void publishSector(uint32_t world,uint32_t camera) {
    auto& sectors=visibility.sectors;
    auto writable=[](uint32_t a,size_t n){return memory->writable(a,n);};
    if (!sectors.select(readSceneGuest,world,camera,true) || !sectors.publish(writable,ptr))
        throw GuestStop("Invalid native sector selection");
}
int fo2_sector_begin(uint32_t world,uint32_t camera) {
    auto& v=visibility;
    auto& sectors=v.sectors;
    sectors.checking=false;
#if defined(FO2_METAL) && defined(NFS_R36S)
    bool primary=v.prepared && camera==nodeMirror.camera && world==v.world;
    if (!primary && (fo2_rt_scene_enabled || !fo2RaceSceneVisible())) return 0;
    if (primary ? v.owned : SceneQueues::ownPrimary()) {
        publishSector(world,camera);
        return 1;
    }
    sectors.checking=sectors.select(readSceneGuest,world,camera,false);
    if (!sectors.checking && !v.invalid++)
        std::fprintf(stderr,"[FO2 SECTOR] invalid world=%x camera=%x sector=%u\n",world,camera,sectors.plan.sector);
#endif
    return 0;
}
void fo2_sector_end() {
    auto& v=visibility;
    auto& sectors=v.sectors;
    if (!sectors.checking) return;
    sectors.checking=false;
    if (!sectors.compare(readSceneGuest) && ++v.mismatches<=3)
        std::fprintf(stderr,"[FO2 SECTOR DIFF] view=%u sector=%u actual=%u previous=%u\n",
            v.views,sectors.plan.sector,read32(sectors.world+0x178),sectors.previous);
}
void fo2_camera_fixed() {
    auto& v=visibility;
    publishSector(v.world,nodeMirror.camera);
    if (!v.start(readSceneGuest,v.world,v.descriptor,true)) invalidVisibility();
}
static void publishMovingIndex() {
    auto writable=[](uint32_t a,size_t n){return memory->writable(a,n);};
    if (!visibility.index.publish(writable,ptr)) throw GuestStop("Invalid moving index destination");
}
int fo2_aux_begin(uint32_t world,uint32_t camera,uint32_t output,uint32_t parameter,uint32_t partition) {
#if defined(FO2_METAL) && defined(NFS_R36S)
    auto& a=auxiliaryView;
    auto& v=visibility;
    a.checking=false;
    if (fo2_rt_scene_enabled || !fo2RaceSceneVisible()) return 0;
    bool own=SceneQueues::ownPrimary();
    if (partition && world && world<=UINT32_MAX-0x17b && !read32(world+0x13c)) {
        ++a.empty;
        return own;
    }
    ++(partition?a.partitions:a.mixed);
    v.read=readSceneGuest;
    if (!a.prepare(world,camera,output,parameter,partition)) {
        if (!v.invalid++) std::fprintf(stderr,"[FO2 AUX] invalid camera partition=%u world=%x output=%x\n",partition,world,output);
        if (own) throw GuestStop("Invalid native auxiliary camera");
        return 0;
    }
    if (!own) {
        a.checking=true;
        return 0;
    }
    publishSector(world,camera);
    if (!partition) {
        ++v.auxiliary;
        if (!v.index.plan(readSceneGuest,world)) throw GuestStop("Invalid auxiliary index");
        publishMovingIndex();
    }
    if (!a.finish(true,[](uint32_t p,size_t n){return memory->writable(p,n);},ptr))
        throw GuestStop("Invalid auxiliary visibility");
    return 1;
#else
    return 0;
#endif
}
void fo2_aux_end() {
    auto& a=auxiliaryView;
    if (!a.checking) return;
    a.checking=false;
    if (!a.finish(false,[](uint32_t p,size_t n){return viewSceneGuest(p,n)!=nullptr;},ptr) &&
        ++visibility.mismatches<=3)
        std::fprintf(stderr,"[FO2 AUX DIFF] partition=%d count=%zu/%u nodes=%u\n",
            a.split,a.tree.visible.size(),(read32(a.output)-a.base)/8,a.tree.nodes);
}
void fo2_camera_moving() {
    auto& v=visibility;
    publishMovingIndex();
    if (!v.updated(v.world,v.camera.scale)) invalidVisibility();
    auto peak=v.descriptor+16;
    if (v.tree.visible.size()>read32(peak)) write32(peak,uint32_t(v.tree.visible.size()));
    v.published=true;
    ++v.native;
}
int fo2_visibility_fixed(uint32_t world,uint32_t camera) {
    auto& v=visibility;
    if (!nodeMirror.queues || camera!=nodeMirror.camera) return 0;
    auto output=read32(0x8d8180);
    if (output!=v.descriptor) return 0;
    if (!v.prepared || v.owned || world!=v.world || !v.start(readSceneGuest,world,output,false)) return invalidVisibility();
    v.active=true;
    return 0;
}
// An earlier pass can consume the dirty mask before the primary camera.
// Refit at that same point while leaving its traversal and camera intact.
int fo2_index_before(uint32_t world) {
    auto& v=visibility;
    v.checkAuxiliary=false;
#if defined(FO2_METAL) && defined(NFS_R36S)
    if (v.active || fo2_rt_scene_enabled || !fo2RaceSceneVisible()) return 0;
    ++v.auxiliary;
    if (!v.index.plan(readSceneGuest,world)) {
        ++v.invalid;
        if (SceneQueues::ownPrimary()) throw GuestStop("Invalid auxiliary moving index");
        return 0;
    }
    if (SceneQueues::ownPrimary()) {
        publishMovingIndex();
        return 1;
    }
    v.checkAuxiliary=true;
#endif
    return 0;
}
void fo2_visibility_moving(uint32_t world,uint32_t scale) {
    auto& v=visibility;
    if (!v.active && !v.checkAuxiliary) return;
    if (!v.index.compare(readSceneGuest) && ++v.mismatches==1)
        std::fprintf(stderr,"[FO2 INDEX DIFF] view=%u leaves=%zu\n",v.views,v.index.leaves.size());
    v.checkAuxiliary=false;
    if (!v.active) return;
    float reference;
    std::memcpy(&reference,&scale,4);
    ++v.scales;
    if (reference!=v.camera.scale) ++v.mismatches;
    if (!v.updated(world,v.camera.scale)) invalidVisibility();
}
void fo2_visibility_finish() {
    auto& v=visibility;
    if (!v.active) return;
    v.active=false;
    if (!v.owned && !v.compare()) invalidVisibility();
}
void fo2_verify_ground(uint32_t source,uint32_t world,uint32_t map,uint16_t control) {
    auto& v=visibility;
    if (!nodeMirror.queues || !v.descriptor || v.owned || !v.read) return;
    uint16_t expected=0;
    uint8_t actual[3];
    if (!v.ground(source,world,map,control,expected) || !readSceneGuest(source,actual,3)) {
        if (!v.invalid++) std::fprintf(stderr,"[FO2 GROUND] invalid source=%x world=%x map=%x\n",source,world,map);
        return;
    }
    ++v.checked;
    if (actual[0] || expected!=(actual[1]|actual[2]<<8)) {
        if (++v.mismatches<=3)
            std::fprintf(stderr,"[FO2 GROUND] query=%llu predicted=%04x actual=%02x%02x source=%x control=%x\n",
                         v.queries,expected,actual[2],actual[1],source,control);
    }
}
int fo2_dispatch_visible(uint32_t context,uint32_t camera,uint32_t queues,
                         uint32_t world,uint32_t map,uint16_t control) {
    auto& v=visibility;
    if (!nodeMirror.queues || v.descriptor!=context+0x1a8 || camera!=nodeMirror.camera ||
        queues!=nodeMirror.queues) return 0;
    v.cursor=0;
    if (!trackAudit.primary.owned) return 0;
    if (!v.published || v.active || read32(v.descriptor)!=v.begin ||
        !readSceneGuest(camera+0x11c,&nodeMirror.view.scale,4) || !std::isfinite(nodeMirror.view.scale))
        throw GuestStop("Invalid native visibility handoff");
    auto& p=trackAudit.primary;
    while (v.cursor<v.tree.visible.size()) {
        auto node=v.tree.visible[v.cursor].object;
        fo2guest::SceneVisibility::Flags flags;
        if (!v.flags(node,flags)) throw GuestStop("Invalid object flag source");
        if (map && flags.dirty) {
            uint16_t value;
            if (!v.ground(flags.source,world,map,control,value) || !memory->writable(flags.source,3))
                throw GuestStop("Invalid native ground query");
            const uint8_t bytes[]={0,uint8_t(value),uint8_t(value>>8)};
            std::memcpy(ptr(flags.source,3),bytes,sizeof bytes);
            flags.value=1u|(uint32_t(value)<<16);
        }
        if (flags.source) {
            if (!memory->writable(node+12,4)) throw GuestStop("Invalid object flag destination");
            write32(node+12,flags.value);
            ++v.flagged;
        }
        auto type=read32(node);
        unsigned index;
        switch (type) {
        case 0x67ae30: {
            auto errors=nodeMirror.stats.invalid;
            nodeMirror.capture(readSceneGuest,node,false);
            if (errors!=nodeMirror.stats.invalid) throw GuestStop("Invalid native scene node");
            index=0;
            break;
        }
        case 0x67d558: index=1; break;
        case 0x67d550: index=2; break;
        case 0x67b190: index=3; break;
        default: throw GuestStop("Unsupported native visible object");
        }
        nodeMirror.visit(node,type);
        ++p.bypassed[index];
        ++v.cursor;
        ++v.dispatched;
    }
    nodeMirror.visibleContext=v.descriptor-0x1a8;
    ++v.completed;
    return 1;
}
void fo2_verify_dispatch(uint32_t node,uint32_t mask) {
    auto& v=visibility;
    if (!nodeMirror.queues || !v.descriptor || v.owned || !v.read) return;
    fo2guest::SceneVisibility::Flags flags;
    if (v.cursor>=v.tree.visible.size() || v.tree.visible[v.cursor].object!=node ||
        v.tree.visible[v.cursor].mask!=mask || !v.flags(node,flags)) {
        ++v.mismatches;
        return;
    }
    if (flags.source) {
        if (read32(node+12)!=flags.value) ++v.mismatches;
        ++v.flagged;
    }
    ++v.cursor;
    ++v.dispatched;
}
int fo2_skip_writer(uint32_t type,uint32_t,uint32_t camera,uint32_t queues,uint32_t projection) {
    auto& p=trackAudit.primary;
    if (!p.owned || !queues || queues!=nodeMirror.queues || camera!=nodeMirror.camera ||
        !projection || type!=0x673ba4) return 0;
    ++p.bypassed[4];
    return 1;
}
uint32_t fo2_tree_limit(uint32_t descriptor,uint32_t end) {
    const auto offset=descriptor-nodeMirror.queues;
    if (offset%16 || offset<13*16 || offset>16*16) return end;
    return trackAudit.primary.limit(offset/16,end);
}
void* fo2_tree_begin(uint32_t descriptor) {
    if (!fo2_mirror_nodes || !nodeMirror.counted || !nodeMirror.queues || !SceneQueues::usePrimary() ||
        descriptor<nodeMirror.queues || (descriptor-nodeMirror.queues)%16) return nullptr;
    auto slot=(descriptor-nodeMirror.queues)/16;
    if (slot<13 || slot>16) return nullptr;
    auto begin=read32(descriptor),end=fo2_tree_limit(descriptor,read32(descriptor+4));
    if (begin==end) return nullptr;
    auto input=trackAudit.primary.bindTree(slot,begin,end);
    if (!input && trackAudit.primary.owned) throw GuestStop("Native tree binding failed");
    return input;
}
uint32_t fo2_tree_word(void* input,uint32_t address) {
    uint32_t value;
    if (!static_cast<fo2guest::PrimaryQueueAudit::TreeInput*>(input)->word(address,value))
        throw GuestStop("Tree record outside verified bucket");
    return value;
}
void fo2_tree_end() { trackAudit.primary.finishTree(); }
int fo2_node_begin(uint32_t node,uint32_t stack) {
    auto first=nodeMirror.view.meshes.size();
    if (!nodeMirror.begin(readSceneGuest,node,stack)) return 0;
    // Resolve only the candidate's geometry. Bounds are optional and cannot
    // change queue membership. Deformed meshes use their current CPU bytes.
    for (auto i=first;i<nodeMirror.view.meshes.size();++i) {
        auto& mesh=nodeMirror.view.meshes[i];
        ++nodeMirror.stats.meshes;
        fo2scene::Item item{};
        uint32_t object=nodeMirror.addresses[mesh.mesh-1];
        if (!fo2guest::readMesh(readSceneGuest,{object,0,0,fo2scene::identity},0,item.mesh,
                                nodeMirror.boundBudget)) continue;
        nodeMirror.boundBudget-=item.mesh.updatedVertices.size()+item.mesh.updatedIndices.size();
        item.bindBuffers();
        if (!item.validRanges()) continue;
        auto box=fo2scene::bounds(item);
        bool finite=true;
        for (unsigned k=0;k<3;++k)
            finite=finite && std::isfinite(box.lo[k]) && std::isfinite(box.hi[k]);
        if (!finite) continue;
        mesh.local=box;
        mesh.bounded=true;
        ++nodeMirror.stats.bounded;
    }
    return 1;
}
void fo2_node_end() { nodeMirror.end(readSceneGuest); }
}
static void reportNodes() {
    trackAudit.report();
    const auto& s=nodeMirror.stats;
    uint64_t unmatched=0;
    for (auto count:s.unmatched) unmatched+=count;
    std::fprintf(stderr,"[FO2 NODES] visits=%llu regular=%llu hidden=%llu local=%llu other=%llu invalid=%llu "
        "empty=%llu filtered=%llu full=%llu predicted=%llu actual=%llu mismatches=%llu meshes=%llu bounded=%llu views=%llu covered=%llu unmatched=%llu draws=%llu lod=%llu,%llu,%llu\n",
        s.visits,s.regular,s.hidden,s.local,s.other,s.invalid,s.empty,s.filtered,s.full,
        s.predicted,s.actual,s.mismatches,s.meshes,s.bounded,s.views,s.covered,unmatched,s.draws,s.lod[0],s.lod[1],s.lod[2]);
}
static thread_local bool sceneSubmitted=false;
extern "C" int fo2_scene_submitted() { return sceneSubmitted; }
static void observeScene(uint32_t va,fo2guest::SceneGroup group) {
    const auto material=group.entries ? group.entries->material : g_eax;
    struct Capture {
        fo2scene::Frame frame;
        fo2guest::Track track;
        fo2guest::EnvironmentCache environments;
        fo2scene::ShadowChecks shadowChecks;
        fo2scene::GatherStats gather;
        uint64_t gatherNs=0,gatherCount=0;
        fo2scene::PuddleCache puddles;
        fo2scene::Lighting lighting;
        std::shared_ptr<const fo2scene::ShadowView> shadow;
        std::unordered_map<uint32_t,uint8_t> owners;
        bool shadowPrepared=false;
        fo2scene::Streams streams;
#if defined(FO2_METAL) && defined(__APPLE__)
        fo2scene::ModelBindings models{fo2content::assets()};
        fo2scene::ModelBindings::Counts packed;
#endif
        uint32_t context=0, camera=0, queues=0, slot=20, rejected=0, number=0;
        uint32_t attempted=0, queued=0, projectionFailed=0, meshFailed=0, packetFailed=0;
        unsigned primary=0,secondary=0,multi=0,invalid=0;
        bool disabled=false;
        fo2render::TraceScene geometry;
        uint32_t candidates=0;
        size_t remaining=16u<<20;
    };
    static thread_local Capture c;
    static const char* preview=std::getenv("FO2_SCENE_PREVIEW");
    sceneSubmitted=false;
    auto* audit=fo2guest::sceneAudit();
    if (audit && va==0x004C9DC0u) audit->boundary();
    if (fo2_mirror_nodes && (va==0x004C9DC0u || va==0x004C9B80u)) {
        auto& p=trackAudit.primary;
        if (p.owned) {
            if (!visibility.published || visibility.active || !nodeMirror.visibleContext) throw GuestStop("Incomplete native visibility");
            if (!p.ready || p.treeInput.records) throw GuestStop("Incomplete native primary view");
            for (auto& bucket:p.records) if (!bucket.empty()) throw GuestStop("Undrained native queue");
        }
        p.owned=p.ready=false;
        nodeMirror.reset();
        visibility.descriptor=0;
        visibility.prepared=false;
        visibility.active=visibility.published=false;
    }
    if (c.disabled) return;
    static thread_local SceneQueues sorter;
    const bool sort=va==0x00553CA0u || va==0x00554380u || va==0x00554670u || va==0x00555DC0u;
    if (sort || va==0x004C9DC0u) sorter.finish();
    if (va==0x00557060u || va==0x00557320u || va==0x00557140u) sorter.check(va,material);
    auto read=readSceneGuest;
    auto packetProjection=[&](fo2scene::Matrix& projection) {
        if (trackAudit.primary.owned) {
            if (!visibility.prepared) throw GuestStop("Missing native primary camera");
            projection=visibility.camera.projection;
            return true;
        }
        if (!fo2guest::transform(read,0x8e5f40,projection)) return false;
        if (visibility.prepared && c.queues==nodeMirror.queues) {
            ++visibility.packetChecks;
            visibility.drawDiffs+=projection!=visibility.camera.projection;
        }
        return true;
    };
    auto arg=[&](uint32_t offset) {
        uint32_t v=0;
        if (g_esp<=UINT32_MAX-offset) read(g_esp+offset,&v,4);
        return v;
    };
    // Account for early returns before the existing direct-packet counters.
    struct Visit {
        fo2guest::SceneLoopAudit* audit;
        uint32_t va,slot=20,material=0;
        const char* reason="context";
        bool culled=false;
        ~Visit() {
            if (!audit || !audit->active || (va!=0x00557060u && va!=0x00557320u && va!=0x00557140u &&
                va!=0x00555A60u && va!=0x00555B60u)) return;
            uint32_t ids[2]={UINT32_MAX,UINT32_MAX},blend=UINT32_MAX;
            if (material && material<=UINT32_MAX-147) {
                readSceneGuest(material+140,ids,8);
                readSceneGuest(material+20,&blend,4);
            }
            auto result=sceneSubmitted ? (culled ? "culled" : "queued") : reason;
            ++audit->loops[{va,slot,ids[0],ids[1],blend,result}];
        }
    } visit{audit,va};
    bool startedGroup=false;
    try {
        if (va==0x004C9DC0u) {
            if (!c.queues) c.track={};
            if (c.queues) ++c.number;
            if (fo2_mirror_nodes && c.queues && c.number%120==0 &&
                (audit || std::getenv("FO2_SCENE_STATS") || !SceneQueues::ownPrimary())) {
                visibility.report();
                const auto& aux=auxiliaryView;
                std::fprintf(stderr,"[FO2 AUX] mixed=%u partitions=%u empty=%u checks=%u writes=%u pairs=%llu depths=%llu\n",
                    aux.mixed,aux.partitions,aux.empty,aux.checks,aux.writes,aux.pairs,aux.depths);
                if (trackAudit.primary.produced) trackAudit.primary.reportOwned();
                else reportNodes();
            }
            if (audit && c.number && c.number%120==0)
                std::fprintf(stderr,"[FO2 SORT] mode=%s queues=%llu records=%llu declined=%llu direct=%llu fallback=%llu\n",
                    sorter.verify ? "verify" : "native",(unsigned long long)sorter.batches,
                    (unsigned long long)sorter.records,(unsigned long long)sorter.declined,
                    (unsigned long long)sorter.directGroups,(unsigned long long)sorter.guestGroups);
            if (c.queues && (c.number<=3 || c.number%120==0)) {
                std::fprintf(stderr,"[FO2 SCENE] frame=%u groups=%zu instances=%zu rejected=%u\n",
                    c.number,c.frame.batches.size(),c.frame.instances.size(),c.rejected);
                if (c.attempted)
                    std::fprintf(stderr,"[FO2 SCENE] attempted=%u queued=%u projection_fail=%u mesh_fail=%u packet_fail=%u enqueue_fail=%u\n",
                        c.attempted,c.queued,c.projectionFailed,c.meshFailed,c.packetFailed,
                        c.attempted-c.queued-c.projectionFailed-c.meshFailed-c.packetFailed);
            }
            c.attempted=c.queued=c.projectionFailed=c.meshFailed=c.packetFailed=0;
#if defined(FO2_METAL) && defined(NFS_R36S)
            if (preview && *preview && c.number==60 && c.queues) {
                std::fprintf(stderr,"[FO2 SCENE] candidates=%u vertices=%zu triangles=%zu\n",
                    c.candidates,c.geometry.positions.size(),c.geometry.meshIds.size());
                if (!c.geometry.indices.empty()) {
                    fo2PreviewScene(c.geometry,preview);
                }
                c.geometry={};
            }
#endif
#if defined(FO2_METAL) && defined(__APPLE__)
            if (c.number%120==0) {
                c.models.prune();
                if (std::getenv("FO2_CONTENT_TRACE") && (c.packed.pairs || c.packed.indicesOnly))
                    std::fprintf(stderr,"[FO2 MODELS] frame=%u pairs=%u indices_only=%u layered=%u early_indices=%u early_vertices=%u\n",
                                 c.number,c.packed.pairs,c.packed.indicesOnly,c.packed.layered,
                                 c.packed.earlyIndices,c.packed.earlyVertices);
                c.packed={};
            }
#endif
            c.streams.advance();
            c.remaining=16u<<20;
            c.frame.clear();
            c.shadow.reset();
            c.owners.clear();
            c.shadowPrepared=false;
            c.queues=c.rejected=0;
            c.slot=20;
        } else if (va==0x004C9B80u) {
            c.queues=0;
            c.slot=20;
            uint32_t context=arg(4), camera=arg(8), views=0;
            if (!fo2RaceSceneVisible()) return;
            static const bool traceViews=std::getenv("FO2_SCENE_INVENTORY")!=nullptr;
            auto note=[&](unsigned& counter) {
                if (traceViews && (++counter==1 || counter%120==0))
                    std::fprintf(stderr,"[FO2 VIEWS] primary=%u secondary=%u multi=%u invalid=%u views=%u\n",
                                 c.primary,c.secondary,c.multi,c.invalid,views);
            };
            if (arg(12)) { note(c.secondary);return; }
            if (!context || context>UINT32_MAX-0x1bf || !camera || camera>UINT32_MAX-0xbf ||
                !read(context+0x1bc,&views,4) || !views) { note(c.invalid);return; }
            if (views!=1) { note(c.multi);return; }
            if (!fo2guest::transform(read,camera+0x80,c.frame.camera)) { note(c.invalid);return; }
            note(c.primary);
            static const bool unlit=[] {
                auto mode=std::getenv("FO2_SCENE_UNLIT");
                return mode && !std::strcmp(mode,"1");
            }();
            c.lighting=unlit ? fo2scene::Lighting{} : fo2guest::readLighting(read,context);
            c.context=context;
            c.camera=camera;
            read(context+0x1b4,&c.queues,4);
            if (fo2_mirror_nodes) {
                visibility.descriptor=context+0x1a8;
                nodeMirror.queues=c.queues;
                nodeMirror.camera=camera;
                nodeMirror.view.camera=c.frame.camera;
            }
            if (audit) audit->active=c.queues!=0;
            if (fo2scene::live() && c.queues) {
#if defined(FO2_METAL) && defined(__APPLE__)
                c.track.prepare(read,context,&fo2content::assets(),fo2content::verify());
#else
                c.track.prepare(read,context);
#endif
                c.lighting.ground=c.track.ground;
#if defined(FO2_METAL) && defined(NFS_R36S)
                trackAudit.primary.owned=SceneQueues::ownPrimary() && !fo2_rt_scene_enabled &&
                    !fo2scene::unavailable.load() && fo2scene::directBodies() && fo2guest::nativeTrees() && c.track.owner;
#endif
            }
#if defined(FO2_METAL) && defined(NFS_R36S)
        } else if (va==0x00557140u) {
            visit.slot=17; visit.material=material;
            static const bool drivers=[] {
                auto flag=std::getenv("FO2_SCENE_DRIVERS"),normals=std::getenv("FO2_SCENE_NORMALS");
                return (!flag || std::strcmp(flag,"0")) && (!normals || std::strcmp(normals,"1"));
            }();
            if (!drivers || !c.queues || (!group.entries && g_ecx!=c.queues) || !c.lighting.valid ||
                !fo2scene::live() || !fo2scene::directBodies() || fo2_rt_scene_enabled ||
                fo2scene::unavailable.load()) return;
            fo2scene::Packet packet;
            packet.camera=c.frame.camera;
            packet.lighting=c.lighting;
            packet.shadow=c.shadow;
            if (!packetProjection(packet.projection) ||
                !fo2guest::Track::validProjection(packet.projection)) return;
            visit.reason="driver";
#if defined(__APPLE__)
            uint32_t blend=0;
            if (material && material<=UINT32_MAX-147 && read(material+20,&blend,4) && blend==2) {
                static thread_local fo2scene::Frame faded;
                faded.clear();
                if (!fo2guest::appendGroup(faded,read,c.queues,17,material,group)) return;
                const auto saved=fo2_exchange_material(0);
                if (audit) audit->slot=17;
                sceneSubmitted=submitNativeGroup(faded,c.queues,false,startedGroup);
                fo2_exchange_material(saved);
                return;
            }
#endif
            sceneSubmitted=fo2guest::submitDrivers(read,
                [](uint32_t a,size_t n){return memory->writable(a,n);},fo2QueueScene,
                [](uint32_t a,uint32_t v){write32(a,v);},c.queues,material,packet,c.remaining,group);
        } else if (va==0x00555A60u || va==0x00555B60u) {
            const uint32_t slot=g_ecx,q=c.queues;
            visit.slot=slot; if (audit) visit.material=arg(4);
            if (!fo2scene::live() || fo2_rt_scene_enabled || !q || g_eax!=q ||
                q>UINT32_MAX-0x14f || (va==0x00555A60u ? slot!=10 : slot!=11 && slot!=12)) return;
            visit.reason="tree";
            uint32_t range[3],list=0;
            if (!read(q+slot*16,range,12) || range[1]>range[2] || !read(q+0x140,&list,4) ||
                !memory->writable(q+slot*16+4,4) || !memory->writable(q+0x144,12)) return;
            range[1]=trackAudit.primary.limit(slot,range[1]);
            if (range[0]==range[1]) { sceneSubmitted=visit.culled=true; return; }
            fo2scene::Packet packet;
            packet.camera=c.frame.camera;
            packet.lighting=c.lighting;
            packet.shadow=c.shadow;
            auto* native=fo2_mirror_nodes && nodeMirror.counted && nodeMirror.queues==q && SceneQueues::usePrimary()
                ? trackAudit.primary.take(slot,range[0],range[1]) : nullptr;
            if (trackAudit.primary.owned && !native) throw GuestStop("Native leaf binding failed");
            if (!packetProjection(packet.projection) ||
                !fo2guest::Track::validProjection(packet.projection) ||
                !c.track.trees(read,range[0],range[1],slot,arg(4),packet,native)) return;
            size_t draws=packet.items.size();
            if (std::getenv("FO2_SCENE_NORMALS") && !std::strcmp(std::getenv("FO2_SCENE_NORMALS"),"1")) {
                packet.material={};
                packet.lighting={};
            }
            static const bool extend=[] {
                auto hdr=std::getenv("FO2_SCENE_HDR"),flag=std::getenv("FO2_SCENE_FAR_TREES");
                return hdr && !std::strcmp(hdr,"1") && (!flag || std::strcmp(flag,"0"));
            }();
            size_t extra=extend && packet.lighting.valid ? c.track.extendTrees(slot,arg(4),packet) : 0;
            size_t batches=packet.items.size()-draws;
            visit.reason="enqueue";
            if (!draws) visit.culled=true;
            else if (!fo2QueueScene(std::move(packet))) return;
            // Both specialized pass loops consume the queue and reset the cached world.
            sceneSubmitted=true;
            if (native) {
                trackAudit.primary.treeReads[slot-10]+=native->size();
                trackAudit.primary.records[slot].clear();
            }
            write32(q+slot*16+4,range[0]);
            write32(q+0x144,list);
            write32(q+0x14c,q);
            if (c.number%120==0 && std::getenv("FO2_SCENE_STATS"))
                std::fprintf(stderr,"[FO2 TREES] slot=%u queued=%u draws=%zu extra=%zu batches=%zu\n",slot,(range[1]-range[0])/16,draws,extra,batches);
#endif
        } else if (sort) {
            const bool two=va==0x00554380u,depth=va==0x00554670u;
            const auto q=(two || depth) ? g_esi : arg(4);
            if (trackAudit.primary.owned && q && q==c.queues && !nodeMirror.counted) {
                if (!visibility.prepared ||
                    !trackAudit.produce(read,c.context,g_fpu_cw,c.track,nodeMirror,visibility.camera.projection))
                    throw GuestStop("Native primary queue assembly failed");
            } else if (fo2_mirror_nodes && q && q==c.queues && !nodeMirror.counted) {
                auto failures=[] {
                    return trackAudit.invalid+trackAudit.instances.invalid+trackAudit.vehicles.invalid+
                           trackAudit.foliage.invalid+nodeMirror.stats.invalid;
                };
                const auto before=failures();
                nodeMirror.inventory(read);
                trackAudit.instances.compare(read,c.context,nodeMirror);
                trackAudit.foliage.compare(read,c.context,g_fpu_cw,nodeMirror);
                trackAudit.vehicles.compare(read,nodeMirror);
                fo2scene::Matrix projection{};
                if (fo2guest::transform(read,0x8e5f40,projection)) {
                    ++visibility.drawChecks;
                    visibility.drawDiffs+=projection!=visibility.camera.projection;
                    trackAudit.compare(read,c.track,nodeMirror,projection);
                }
                else ++trackAudit.invalid;
                trackAudit.primary.compare(nodeMirror,trackAudit.surfaceBase,trackAudit.surfaceCount,
                    trackAudit.foliage.plan,trackAudit.vehicles.plan,before==failures());
            }
            c.slot=c.queues && q==c.queues ? (depth ? g_eax : arg(two ? 4 : 8)) : 20;
#if defined(FO2_METAL) && defined(NFS_R36S)
            if (c.slot<20 && fo2scene::live() && !fo2_rt_scene_enabled && !fo2scene::unavailable.load())
                sceneSubmitted=sorter.submit(va,q,c.slot,startedGroup,
                    fo2_mirror_nodes && nodeMirror.counted && nodeMirror.queues==q ? &trackAudit.primary : nullptr,
                    [](uint32_t pass,fo2guest::SceneGroup batch) {
                    // Mirror NFS_RT_SCOPE without entering the recompiled pass.
                    struct Scope {
                        uint32_t token;
                        ~Scope() { if (token!=UINT32_MAX) fo2_exchange_material(token); }
                    } scope{pass==0x557140 ? UINT32_MAX : fo2_exchange_material(0)};
                    observeScene(pass,batch);
                    return sceneSubmitted;
                });
#endif
        } else if ((va==0x00557060u || va==0x00557320u) && c.queues && (group.entries || arg(4)==c.queues) && material) {
            const bool twoPass=va==0x00557320u;
            visit.material=material; visit.reason="list";
            if (!group.entries) {
                // Other sorters also call 557060. Derive their slot from the first record.
                uint32_t list=0,entry=0;
                if (c.queues>UINT32_MAX-0x147 || !read(c.queues+0x140,&list,4) || !read(list,&entry,4)) {
                    ++c.rejected;
                    return;
                }
                auto owns=[&](uint32_t slot) {
                    uint32_t bounds[2];
                    return slot<20 && read(c.queues+slot*16,bounds,8) && entry>=bounds[0] && entry<bounds[1];
                };
                if (!owns(c.slot)) {
                    c.slot=0;
                    while (c.slot<20 && !owns(c.slot)) ++c.slot;
                }
            }
            if (audit) audit->slot=c.slot;
            visit.slot=c.slot; visit.reason="group";
            // Keep the new path out of the primary frame's instance budget.
            static thread_local fo2scene::Frame scratch;
            auto& groupFrame=twoPass ? scratch : c.frame;
            if (twoPass) scratch.clear();
            const auto* pendingRecords=group.pending;
            if (!fo2guest::appendGroup(groupFrame,read,c.queues,c.slot,material,group)) {
                ++c.rejected;
                return;
            }
#if defined(FO2_METAL) && defined(NFS_R36S)
            if (!twoPass) sceneGroupProgram=fo2guest::groupProgram(read,c.slot,material);
            const bool snapshot=preview && *preview && c.number==59;
            bool direct=fo2scene::live() && !fo2_rt_scene_enabled && !fo2scene::unavailable.load();
            visit.reason="policy";
            const bool projection=c.slot==4 &&
                (sceneGroupProgram==fo2scene::GroupProgram::ShadowProjection ||
                 sceneGroupProgram==fo2scene::GroupProgram::Modulate);
            if (direct && (twoPass || (projection && !snapshot)) && c.queues<=UINT32_MAX-0x14f &&
                memory->writable(c.queues+0x14c,4)) {
                if (twoPass && (material>UINT32_MAX-0x6b || !memory->writable(material+0x14,8) ||
                                !memory->writable(material+0x68,4))) return;
                visit.reason="renderer";
#if defined(__APPLE__)
                if (submitNativeGroup(groupFrame,c.queues,twoPass,startedGroup)) {
                    sceneSubmitted=true;
                    return;
                }
#endif
                auto invoke=[&](uint32_t renderer,uint32_t method,const std::vector<uint32_t>& args) {
                    startedGroup=true;
                    const auto saved=g_ecx;
                    g_ecx=renderer;
                    auto result=callGuest(method,args);
                    g_ecx=saved;
                    return result;
                };
                auto write=[&](uint32_t a,uint32_t v){startedGroup=true; write32(a,v);};
                sceneSubmitted=twoPass
                    ? fo2guest::runMaterialGroup<true>(groupFrame,c.queues,read,write,invoke)
                    : fo2guest::runMaterialGroup<false>(groupFrame,c.queues,read,write,invoke);
                if (sceneSubmitted) return;
            }
            if (twoPass) return;
            if (direct || snapshot) {
                fo2scene::Packet packet;
                static const bool normals=[] {
                    auto mode=std::getenv("FO2_SCENE_NORMALS");
                    return mode && !std::strcmp(mode,"1");
                }();
                if (direct && !normals) {
                    static const bool terrain=[] {
                        auto mode=std::getenv("FO2_SCENE_TERRAIN");
                        return !mode || std::strcmp(mode,"0");
                    }();
                    static const bool parts=[] {
                        auto mode=std::getenv("FO2_SCENE_VEHICLE_PARTS");
                        return !mode || std::strcmp(mode,"0");
                    }();
                    if (parts && c.lighting.valid && fo2scene::directBodies() && (c.slot==7 || c.slot==8))
                        packet.material.part=fo2guest::vehiclePart(read,c.slot,material);
                    if (packet.material.part!=fo2scene::VehiclePart::None) {
                        packet.material.cubes[0]=fo2guest::baseColor(read,material+4);
                        if (packet.material.cubes[0]) packet.material.baseColor=fo2guest::baseColor(read,material);
                    } else if (c.slot==8 && c.lighting.valid && fo2scene::nativePuddles() &&
                        fo2guest::puddleMaterial(read,material)) {
                        packet.material.puddle=true;
                        packet.material.baseColor=fo2guest::baseColor(read,material);
                    } else if (fo2guest::basicMaterial(read,material,&packet.material.surface)) {
                        if (!packet.material.surface.layered) {
                            packet.material.baseColor=fo2guest::baseColor(read,material);
                        } else if (fo2scene::directBodies() && c.lighting.valid) {
                            packet.material.damage=fo2guest::baseColor(read,material+8);
                            packet.material.cubes={fo2guest::baseColor(read,material+4),fo2guest::baseColor(read,material+12)};
                            if (packet.material.damage && packet.material.cubes[0] && packet.material.cubes[1])
                                packet.material.baseColor=fo2guest::baseColor(read,material);
                        }
                    } else if (terrain && (packet.material.detail=fo2guest::terrainDetail(read,material)))
                        packet.material.baseColor=fo2guest::baseColor(read,material);
                    if (packet.material.baseColor && !packet.material.surface.layered && !packet.material.puddle &&
                        packet.material.part==fo2scene::VehiclePart::None) {
                        packet.material.surface.environment=fo2guest::environmentMaterial(read,material,packet.material.detail!=0,
                            fo2render::materialReuseEnabled() ? &c.environments : nullptr);
                    }
                    visit.reason="material";
                    direct=packet.material.baseColor!=0;
                    if (!direct && !snapshot) {
#if defined(__APPLE__)
                        if ((c.slot==1 || c.slot==2 || c.slot==5 || c.slot==7 || c.slot==8) &&
                            c.queues<=UINT32_MAX-0x14f && memory->writable(c.queues+0x14c,4))
                            sceneSubmitted=submitNativeGroup(c.frame,c.queues,false,startedGroup);
#endif
                        return;
                    }
                }
                if (direct) { ++c.attempted; visit.reason="projection"; }
                packet.lighting=c.lighting;
                packet.camera=c.frame.camera;
                const bool valid=packetProjection(packet.projection);
                const auto& p=packet.projection;
                if (!valid || !fo2guest::Track::validProjection(p)) {
                    if (direct) ++c.projectionFailed;
                    return;
                }
                if (direct) visit.reason="mesh";
                auto& group=c.frame.batches.back();
                uint32_t shader=0;
                const bool trackMaterial=direct && !normals && c.slot==1 && read(material+140,&shader,4);
                const bool rim=trackMaterial && shader==9;
                packet.material.unlit=trackMaterial && shader==40;
                packet.items.reserve(group.count);
                for (auto i=group.first;i<c.frame.instances.size();++i) {
                    const auto& instance=c.frame.instances[i];
                    if (direct && packet.material.part!=fo2scene::VehiclePart::None && !instance.transformKey)
                        return; // Only the rigid, transformed vehicle layout is understood.
                    if (direct && !snapshot && instance.world==fo2scene::identity) {
                        auto found=c.track.lookup.find(instance.object);
                        if (found!=c.track.lookup.end()) {
                            const auto& fixed=c.track.meshes[found->second];
                            if (!fixed.tree && fixed.material==material) {
                                if (c.track.select(packet.camera,p).visible[found->second])
                                    packet.items.push_back(fixed.item);
                                continue;
                            }
                        }
                    }
                    fo2scene::Mesh mesh;
                    fo2guest::MeshReuse reuse{direct ? &c.streams : nullptr,viewSceneGuest};
                    if (!fo2guest::readMesh(read,c.frame.instances[i],i,mesh,c.remaining,&reuse)) {
                        if (direct) ++c.meshFailed;
                        return;
                    }
                    if (direct && packet.material.detail && !fo2guest::terrainLayout(mesh)) {
                        ++c.meshFailed;
                        direct=false;
                        if (!snapshot) return;
                    }
                    c.remaining-=reuse.matched+mesh.updatedVertices.size()+mesh.updatedIndices.size();
                    if (!packet.add(std::move(mesh),direct?&c.streams:nullptr,c.frame.instances[i].object,
                                    std::move(reuse.vertex),std::move(reuse.index))) {
                        if (direct) { ++c.packetFailed; visit.reason="packet"; }
                        return;
                    }
                    if (fo2scene::isSpring(packet.material.part) &&
                        !fo2guest::poseSpring(read,instance.object,packet.items.back(),packet.material.part,c.remaining)) {
                        ++c.meshFailed;
                        return;
                    }
                    if (instance.transformKey || packet.material.surface.layered || rim) {
                        auto& item=packet.items.back();
                        item.motionKey=(uint64_t(instance.object)<<32)|instance.transformKey;
                        item.rim=rim;
                    }
                }
                if (direct && packet.material.puddle) {
                    visit.reason="puddle";
                    for (auto& item:packet.items)
                        if (!c.puddles.prepare(item,c.frame.instances[item.mesh.instance].object)) return;
                }
                if (direct && packet.items.empty()) {
                    // A complete, validated static group outside the camera.
                    visit.culled=true;
                    --c.attempted;
                    sceneSubmitted=true;
                    return;
                }
                if (snapshot) {
                    c.geometry.projection={p[0],p[5],std::abs(p[10]),p[14]};
                    for (auto& item:packet.items) {
                        ++c.candidates;
                        fo2scene::appendTriangles(c.geometry,item.mesh,packet.camera,item.vertices(),item.indices());
                    }
                }
                if (direct) {
                    static const bool shadows=[] {
                        auto mode=std::getenv("FO2_SCENE_SHADOWS");
                        return !mode || std::strcmp(mode,"0");
                    }();
                    if (shadows && !normals && !packet.material.unlit && packet.lighting.valid) {
                        if (!c.shadowPrepared) {
                            c.shadowPrepared=true;
                            auto start=std::chrono::steady_clock::now();
                            static const bool outside=[] {
                                auto mode=std::getenv("FO2_SCENE_OFFCAMERA");
                                return !mode || std::strcmp(mode,"0");
                            }();
                            static const bool early=std::getenv("FO2_GATHER_BASELINE")==nullptr;
                            c.shadow=fo2guest::shadowView(read,c.queues,packet.camera,packet.lighting,
                                                           outside?c.context:0,c.camera,outside?&c.track:nullptr,&c.owners,
                                                           &c.streams,viewSceneGuest,early ? &c.shadowChecks : nullptr,&c.gather,
                                                           pendingRecords,trackAudit.primary.owned ? &visibility.tree.visible : nullptr);
                            if (pendingRecords) ++trackAudit.primary.shadowViews;
                            if (fo2render::geometryMetrics()) {
                                c.gatherNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(
                                    std::chrono::steady_clock::now()-start).count();
                                if (++c.gatherCount==120) {
                                    const auto& g=c.gather;
                                    std::fprintf(stderr,"[FO2 GATHER] enabled=%d views=120 surfaces=%llu skipped=%llu vertices=%llu reused=%llu indices=%llu indexHits=%llu early=%llu ns=%llu\n",
                                        int(early),g.surfaces,g.skipped,g.vertices,g.reused,g.indices,g.indexHits,g.early,c.gatherNs);
                                    c.gather={};
                                    c.gatherCount=c.gatherNs=0;
                                }
                            }
                            if (c.number%120==0 && std::getenv("FO2_SCENE_STATS"))
                                std::fprintf(stderr,"[FO2 SHADOW] casters=%zu near=%zu far=%zu offscreen=%u surfaces=%u indexed=%zu static=%u leaves=%u selection_failed=%d gather_ms=%.3f\n",
                                    c.shadow?c.shadow->items.size():0,
                                    c.shadow?c.shadow->draws[0].size():0,c.shadow?c.shadow->draws[1].size():0,
                                    c.shadow?c.shadow->offscreen:0,c.track.count,c.track.meshes.size(),
                                    c.shadow?c.shadow->staticCount:0,c.shadow?c.shadow->foliage:0,c.shadow && c.shadow->selectionFailed,
                                    std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count());
                        }
                        packet.shadow=c.shadow;
                    }
                    if (packet.material.surface.layered) {
                        for (auto& item:packet.items) {
                            auto key=c.frame.instances[item.mesh.instance].transformKey;
                            auto owner=c.owners.find(key);
                            if (owner!=c.owners.end()) item.vehicle=owner->second;
                        }
                    }
#ifdef __APPLE__
                    const auto packed=c.models.bind(packet,fo2content::verify());
#endif
                    const auto unlitDraws=packet.material.unlit ? packet.items.size() : 0;
                    visit.reason="enqueue";
                    sceneSubmitted=fo2QueueScene(std::move(packet));
                    if (sceneSubmitted && unlitDraws && c.number<=3 && std::getenv("FO2_SCENE_STATS"))
                        std::fprintf(stderr,"[FO2 SCENE] unlit_draws=%zu\n",unlitDraws);
                    if (sceneSubmitted) {
                        ++c.queued;
#ifdef __APPLE__
                        c.packed.add(packed);
#endif
                    }
                }
            }
#endif
        }
    } catch (...) {
        if (startedGroup || trackAudit.primary.owned) throw; // Never fall back after material side effects.
        visit.reason="exception";
        c.disabled=true;
        std::fprintf(stderr,"[FO2 SCENE] Capture disabled after read failure\n");
    }
}

extern "C" void fo2_scene_observe(uint32_t va) {
    if (originalScenePass && originalScenePass==va) {
        originalScenePass=0;
        sceneSubmitted=false;
        return;
    }
    observeScene(va,{});
}
