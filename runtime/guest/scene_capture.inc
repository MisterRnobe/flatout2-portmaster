#include "../scene/billboard.h"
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
static thread_local bool sceneSubmitted=false;
#ifdef FO2_OBSERVE_AB
#include "ipad4_scene_ab.inc"
#endif
static const void* viewSceneGuest(uint32_t a,size_t n) {
#ifdef FO2_GLES2
    if (!a || !memory || !n) return nullptr;
    if (traceSceneReads.load(std::memory_order_relaxed) && sceneReadTrace)
        sceneReadTrace->record(a,n);
    if (!memory->sceneReadable(a,n)) return nullptr;
#else
    if (!a || !memory || !n || n-1>UINT32_MAX-a || !memory->readable(a,n)) return nullptr;
#endif
    auto data=ptr(a,n);
#ifdef FO2_OBSERVE_AB
    if (sceneab::rec.file && sceneab::rec.depth) sceneab::rec.event(4,a,data,n);
    if (sceneab::recording) sceneab::recording->add(a,data,n);
#endif
    return data;
}
static bool readSceneGuest(uint32_t a, void* dst, size_t n) {
    auto* data=viewSceneGuest(a,n);
    if (!data) {
#ifdef FO2_OBSERVE_AB
        if (sceneab::recording) sceneab::recording->valid=false;
        if (sceneab::rec.file && sceneab::rec.depth) sceneab::rec.event(7,a,&n,sizeof n);
#endif
        return false;
    }
    std::memcpy(dst,data,n);
    return true;
}
#include "scene_sort.inc"
#include "auxiliary_queues.h"
static thread_local fo2guest::NodeMirror nodeMirror;
extern "C" {
int fo2_trace_projectors=std::getenv("FO2_AUDIT_PROJECTORS")!=nullptr;
}
// A paused view can reuse the previous geometry. Invalidate the query evidence
// at the game's vertex-count clear, not at a camera or Present boundary.
struct ProjectorQuery {
    int32_t first=-1,second=-1,filtered=-1;
};
static thread_local std::map<uint32_t,ProjectorQuery> projectorQueries;
extern "C" void fo2_projector_query(uint32_t node,uint32_t step,uint32_t count) {
    auto& q=projectorQueries[node];
    if (!step) q={};
    else if (step==1) q.first=int32_t(count);
    else if (step==2) q.second=int32_t(count);
    else q.filtered=int32_t(count);
}

static void auditProjectors(fo2guest::SceneLoopAudit& audit) {
    const unsigned frame=audit.window*120+audit.frames+1;
    for (const auto& candidate:nodeMirror.view.projections) {
        const auto node=nodeMirror.addresses.at(candidate.parts[0].mesh-1)-0x40;
        const auto& q=projectorQueries[node];
        unsigned blend[2]={};
        for (unsigned j=0;j<2;++j) {
            const auto material=candidate.parts[j].material;
            if (material) readSceneGuest(nodeMirror.addresses.at(material-1)+20,&blend[j],4);
        }
        std::fprintf(stderr,"[FO2 PROJECTOR] view=%u node=%08x queries=%d,%d filtered=%d vertices=%u,%u blend=%u,%u paused=%u\n",
            frame,node,q.first,q.second,q.filtered,unsigned(candidate.parts[0].vertices),
            unsigned(candidate.parts[1].vertices),blend[0],blend[1],unsigned(audit.paused));
    }
}
static thread_local fo2guest::TrackAudit trackAudit;
static thread_local fo2guest::SceneVisibility visibility;
static thread_local fo2guest::AuxiliaryView auxiliaryView{visibility};
static thread_local fo2guest::AuxiliaryQueues auxiliaryQueues;
extern "C" {
int fo2_camera_prepare(uint32_t context,uint32_t camera) {
    auto& v=visibility;
    if (!trackAudit.primary.owned || !nodeMirror.queues || camera!=nodeMirror.camera || v.descriptor!=context+0x1a8) return 0;
    if (!v.prepare(readSceneGuest,context,camera,nodeMirror.view.camera))
        throw GuestStop("Invalid native race camera");
    // Leave the shared list empty for this view, as in native dispatch.
    write32(v.descriptor,read32(v.descriptor+4));
    return 1;
}
static void publishSector(uint32_t world,uint32_t camera) {
    auto& sectors=visibility.sectors;
    auto writable=[](uint32_t a,size_t n){return memory->writable(a,n);};
    if (!sectors.select(readSceneGuest,world,camera) || !sectors.publish(writable,ptr))
        throw GuestStop("Invalid native sector selection");
}
void fo2_camera_fixed() {
    auto& v=visibility;
    publishSector(v.world,nodeMirror.camera);
    if (!v.start(readSceneGuest,v.world,v.descriptor)) throw GuestStop("Invalid static traversal");
}
static void publishMovingIndex() {
    auto writable=[](uint32_t a,size_t n){return memory->writable(a,n);};
    if (!visibility.index.publish(writable,ptr)) throw GuestStop("Invalid moving index destination");
}
int fo2_aux_begin(uint32_t world,uint32_t camera,uint32_t output,uint32_t parameter,
                  uint32_t partition,const void** data,uint32_t* count) {
#if defined(NFS_R36S)
    auto& a=auxiliaryView;
    auto& v=visibility;
    if (!SceneQueues::nativeRace() || !fo2RaceSceneVisible()) return 0;
    if (partition && world && world<=UINT32_MAX-0x17b && !read32(world+0x13c)) {
        if (a.active) throw GuestStop("Nested auxiliary query");
        ++a.empty;
        a.tree.visible.clear();
        a.split=true;
        a.active=true;
        *count=0;
        *data=nullptr;
        return 1;
    }
    ++(partition?a.partitions:a.mixed);
    v.read=readSceneGuest;
    if (!a.prepare(world,camera,output,parameter,partition))
        throw GuestStop("Invalid native auxiliary camera");
    publishSector(world,camera);
    if (!partition) {
        ++v.auxiliary;
        if (!v.index.plan(readSceneGuest,world)) throw GuestStop("Invalid auxiliary index");
        publishMovingIndex();
    }
    if (!a.acquire(*data,*count))
        throw GuestStop("Invalid auxiliary visibility");
    return 1;
#else
    return 0;
#endif
}
void fo2_aux_queues(uint32_t camera,uint32_t queues) {
    auto& plan=auxiliaryQueues;
    if (!plan.build(auxiliaryView,camera,queues) || !memory->writable(queues,320))
        throw GuestStop("Invalid auxiliary queues");
    // Validate all destinations before replacing even the first cursor.
    for (const auto& b:plan.buckets)
        if (!b.records.empty() && !memory->writable(b.begin,b.records.size()*sizeof(fo2guest::AuxiliaryQueues::Record)))
            throw GuestStop("Invalid auxiliary queue storage");
    for (unsigned i=0;i<plan.buckets.size();++i) {
        const auto& b=plan.buckets[i];
        const auto bytes=b.records.size()*sizeof(fo2guest::AuxiliaryQueues::Record);
        if (bytes) std::memcpy(ptr(b.begin,bytes),b.records.data(),bytes);
        write32(queues+16*i+4,b.begin+uint32_t(bytes));
        plan.submitted+=b.records.size();
    }
    const auto count=uint32_t(auxiliaryView.tree.visible.size());
    if (!auxiliaryView.complete(count)) throw GuestStop("Incomplete auxiliary submission");
    plan.objects+=count;
}
void fo2_aux_complete(uint32_t used) {
    if (!auxiliaryView.complete(used)) throw GuestStop("Incomplete auxiliary visibility read");
}
void fo2_camera_moving() {
    auto& v=visibility;
    publishMovingIndex();
    if (!v.updated(v.world,v.camera.scale)) throw GuestStop("Invalid moving traversal");
    auto peak=v.descriptor+16;
    if (v.tree.visible.size()>read32(peak)) write32(peak,uint32_t(v.tree.visible.size()));
    v.published=true;
    ++v.native;
}
int fo2_dispatch_visible(uint32_t context,uint32_t camera,uint32_t queues,
                         uint32_t world,uint32_t map,uint16_t control) {
    auto& v=visibility;
    if (!nodeMirror.queues || v.descriptor!=context+0x1a8 || camera!=nodeMirror.camera ||
        queues!=nodeMirror.queues) return 0;
    if (!trackAudit.primary.owned) return 0;
    if (!v.published || read32(v.descriptor)!=v.begin ||
        !readSceneGuest(camera+0x11c,&nodeMirror.view.scale,4) || !std::isfinite(nodeMirror.view.scale))
        throw GuestStop("Invalid native visibility handoff");
    auto& p=trackAudit.primary;
    for (const auto& visible:v.tree.visible) {
        auto node=visible.object;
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
            if (!nodeMirror.capture(readSceneGuest,node)) throw GuestStop("Invalid native scene node");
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
        ++v.dispatched;
    }
    nodeMirror.visibleContext=v.descriptor-0x1a8;
    ++v.completed;
    return 1;
}
int fo2_native_projectors(uint32_t camera,uint32_t queues) {
    // VehicleAudit gathers and validates the whole registry during assembly.
    return trackAudit.primary.owned && camera==nodeMirror.camera && queues==nodeMirror.queues;
}
}

#if defined(FO2_PACKED_ASSETS) && defined(NFS_R36S)
static void submitBillboards(fo2guest::PrimaryQueueAudit::TreeInput&,uint32_t);
#endif
extern "C" int fo2_tree_pass(uint32_t queues,uint32_t slot,uint32_t material) {
#if defined(FO2_PACKED_ASSETS) && defined(NFS_R36S)
    auto& primary=trackAudit.primary;
    if (!primary.owned || !nodeMirror.counted || !queues || queues!=nodeMirror.queues ||
        slot<13 || slot>16) return 0;
    if (primary.records[slot].empty()) return 1;
    auto* input=primary.bindTree(slot);
    if (!input) throw GuestStop("Native tree binding failed");
    if (auto* audit=fo2guest::sceneAudit(); audit && audit->active)
        ++(slot<=14 ? audit->dependencies.detail : audit->dependencies.billboard);
    submitBillboards(*input,material);
    primary.finishTree();
    return 1;
#else
    return 0;
#endif
}

extern "C" int fo2_scene_submitted() { return sceneSubmitted; }
static void observeScene(uint32_t va,fo2guest::SceneGroup group) {
#ifdef FO2_STREAM_COST
    if (va==0x004C9DC0u) fo2streamcost::boundary(*memory,fo2RaceSceneVisible());
#endif
#ifdef FO2_SIMULATION_ONLY
    ++simObserve;
#endif
    FO2_PIPE_SCOPE(Observe);
#ifdef FO2_GLES2
    auto* repeatStats=fo2host::repeat::enabled() ? &fo2host::repeat::game() : nullptr;
#endif
    const auto material=group.entries ? group.entries->material : g_eax;
#ifdef FO2_OBSERVE_AB
    if (va==0x004C9DC0u) sceneab::report();
    sceneab::Call traceCall(va,group,material);
#endif
    struct Capture {
        fo2scene::Frame frame;
        fo2guest::Track track;
#ifndef FO2_GLES2
        fo2guest::EnvironmentCache environments;
#endif
        fo2scene::ShadowChecks shadowChecks;
        fo2scene::GatherStats gather;
        uint64_t gatherNs=0,gatherCount=0;
        fo2scene::PuddleCache puddles;
        fo2scene::Lighting lighting;
        std::shared_ptr<const fo2scene::ShadowView> shadow;
        std::unordered_map<uint32_t,uint8_t> owners;
        bool shadowPrepared=false;
        fo2scene::Streams streams;
#if defined(FO2_PACKED_ASSETS)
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
    if (SceneQueues::nativeRace() && (va==0x004C9DC0u || va==0x004C9B80u)) {
        auto& p=trackAudit.primary;
        if (p.owned) {
            if (!visibility.published || !nodeMirror.visibleContext) throw GuestStop("Incomplete native visibility");
            if (!p.ready || p.treeInput.records) throw GuestStop("Incomplete native primary view");
            for (auto& bucket:p.records) if (!bucket.empty()) throw GuestStop("Undrained native queue");
        }
        p.owned=p.ready=false;
        nodeMirror.reset();
        visibility.descriptor=0;
        visibility.prepared=false;
        visibility.published=false;
    }
    if (c.disabled) return;
    static thread_local SceneQueues sorter;
    const bool sort=va==0x00553CA0u || va==0x00554380u || va==0x00554670u || va==0x00555DC0u;
    auto read=readSceneGuest;
    auto packetProjection=[&](fo2scene::Matrix& projection) {
        if (trackAudit.primary.owned) {
            if (!visibility.prepared) throw GuestStop("Missing native primary camera");
            projection=visibility.camera.projection;
            return true;
        }
        if (!fo2guest::transform(read,0x8e5f40,projection)) return false;
        return true;
    };
    auto arg=[&](uint32_t offset) {
        uint32_t v=0;
        if (g_esp<=UINT32_MAX-offset) read(g_esp+offset,&v,4);
        return v;
    };
    // Account for early returns before the existing direct-packet counters.
    bool startedGroup=false;
    struct Visit {
        fo2guest::SceneLoopAudit* audit;
        uint32_t va,view,slot,material;
        bool owned;
        const bool& started;
        const char* failure=nullptr;
        const char* reason="context";
        bool culled=false;
        ~Visit() {
#if defined(NFS_R36S)
            if (owned && !sceneSubmitted)
                fo2guest::reportGroupFailure(view,va,slot,material,
                    failure ? "packed" : va==0x557140 ? "driver" : va==0x557320 ? "two-pass" : "mesh",
                    failure ? failure : reason,fo2AuditColorTarget(),fo2AuditUploadSequence(),started);
#endif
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
    } visit{audit,va,c.number+1,group.entries ? group.slotIndex : 20u,
            group.entries ? material : 0u,group.entries!=nullptr,startedGroup};
    try {
        if (va==0x004C9DC0u) {
            FO2_PIPE_SCOPE(Setup);
            if (!c.queues) {
                c.track={};
#ifdef FO2_GLES2
                if (repeatStats) repeatStats->invalidate();
#endif
            }
            if (c.queues) ++c.number;
            if (trackAudit.primary.produced && c.queues && c.number%120==0 &&
                (audit || std::getenv("FO2_SCENE_STATS"))) {
                visibility.report();
                const auto& aux=auxiliaryView;
                std::fprintf(stderr,"[FO2 AUX] mixed=%u partitions=%u empty=%u completed=%u pairs=%llu depths=%llu objects=%llu records=%llu attempted=%llu dropped=%llu\n",
                    aux.mixed,aux.partitions,aux.empty,aux.completed,aux.pairs,aux.depths,
                    auxiliaryQueues.objects,auxiliaryQueues.submitted,auxiliaryQueues.attempted,auxiliaryQueues.dropped);
                trackAudit.primary.reportOwned();
            }
            if (audit && c.number && c.number%120==0)
                std::fprintf(stderr,"[FO2 SORT] mode=native queues=%llu records=%llu groups=%llu direct=%llu\n",
                    (unsigned long long)sorter.batches,
                    (unsigned long long)sorter.records,(unsigned long long)sorter.groups,
                    (unsigned long long)sorter.directGroups);
            if (c.queues && (c.number<=3 || c.number%120==0)) {
                std::fprintf(stderr,"[FO2 SCENE] frame=%u groups=%zu instances=%zu rejected=%u\n",
                    c.number,c.frame.batches.size(),c.frame.instances.size(),c.rejected);
                if (c.attempted)
                    std::fprintf(stderr,"[FO2 SCENE] attempted=%u queued=%u projection_fail=%u mesh_fail=%u packet_fail=%u enqueue_fail=%u\n",
                        c.attempted,c.queued,c.projectionFailed,c.meshFailed,c.packetFailed,
                        c.attempted-c.queued-c.projectionFailed-c.meshFailed-c.packetFailed);
            }
            c.attempted=c.queued=c.projectionFailed=c.meshFailed=c.packetFailed=0;
#if defined(NFS_R36S)
            if (preview && *preview && c.number==60 && c.queues) {
                std::fprintf(stderr,"[FO2 SCENE] candidates=%u vertices=%zu triangles=%zu\n",
                    c.candidates,c.geometry.positions.size(),c.geometry.meshIds.size());
                if (!c.geometry.indices.empty()) {
                    if (!fo2render::previewScene(c.geometry,preview))
                        std::fprintf(stderr,"[FO2 SCENE] preview unavailable\n");
                }
                c.geometry={};
            }
#endif
#if defined(FO2_PACKED_ASSETS)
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
            if (SceneQueues::nativeRace()) {
                visibility.descriptor=context+0x1a8;
                nodeMirror.queues=c.queues;
                nodeMirror.camera=camera;
                nodeMirror.view.camera=c.frame.camera;
            }
            if (audit) {
                audit->active=c.queues!=0;
                audit->paused=fo2PauseMenuOpen();
            }
            if (fo2scene::live() && c.queues) {
#ifdef FO2_GLES2
                fo2host::repeat::Timer trackTime(repeatStats ? &repeatStats->track : nullptr);
#endif
#if defined(FO2_PACKED_ASSETS)
                c.track.prepare(read,context,&fo2content::assets(),fo2content::verify());
#else
                c.track.prepare(read,context);
#endif
                c.lighting.ground=c.track.ground;
#if defined(NFS_R36S)
                trackAudit.primary.owned=SceneQueues::nativeRace() &&
                    !fo2scene::unavailable.load() && fo2scene::directBodies() && fo2guest::nativeTrees() && c.track.owner;
#endif
            }
#if defined(NFS_R36S)
        } else if (va==0x00557140u) {
            FO2_PIPE_SCOPE(Drivers);
            visit.slot=17; visit.material=material;
            static const bool drivers=[] {
                auto flag=std::getenv("FO2_SCENE_DRIVERS"),normals=std::getenv("FO2_SCENE_NORMALS");
                return (!flag || std::strcmp(flag,"0")) && (!normals || std::strcmp(normals,"1"));
            }();
            if (!drivers) { visit.reason="drivers-disabled"; return; }
            if (!c.queues || (!group.entries && g_ecx!=c.queues)) return;
            if (!c.lighting.valid) { visit.reason="lighting"; return; }
            if (!fo2scene::live() || !fo2scene::directBodies() || fo2scene::unavailable.load()) {
                visit.reason="policy";
                return;
            }
            visit.reason="projection";
            fo2scene::Packet packet;
            packet.camera=c.frame.camera;
            packet.lighting=c.lighting;
            packet.shadow=c.shadow;
            if (!packetProjection(packet.projection) ||
                !fo2guest::Track::validProjection(packet.projection)) return;
            visit.reason="driver";
#if defined(FO2_PACKED_ASSETS)
            uint32_t blend=0;
            if (material && material<=UINT32_MAX-147 && read(material+20,&blend,4) && blend==2) {
                static thread_local fo2scene::Frame faded;
                faded.clear();
                if (!fo2guest::appendGroup(faded,read,c.queues,17,material,group)) return;
                const auto saved=fo2_exchange_material(0);
                if (audit) audit->slot=17;
                sceneSubmitted=submitNativeGroup(faded,c.queues,false,startedGroup,group.world,visit.failure);
                fo2_exchange_material(saved);
                return;
            }
#endif
            sceneSubmitted=fo2guest::submitDrivers(read,
                [](uint32_t a,size_t n){return memory->writable(a,n);},fo2QueueScene,
                [](uint32_t a,uint32_t v){write32(a,v);},c.queues,material,packet,c.remaining,group);
        } else if (va==0x00555A60u || va==0x00555B60u) {
            FO2_PIPE_SCOPE(Trees);
            const uint32_t slot=g_ecx,q=c.queues;
            visit.slot=slot; if (audit) visit.material=arg(4);
            if (!fo2scene::live() || !q || g_eax!=q ||
                q>UINT32_MAX-0x14f || (va==0x00555A60u ? slot!=10 : slot!=11 && slot!=12)) return;
            visit.reason="tree";
            uint32_t range[3]{},list=0;
            const fo2guest::SceneBucket* native=nullptr;
            if (trackAudit.primary.owned) {
                if (!nodeMirror.counted || nodeMirror.queues!=q) throw GuestStop("Wrong native leaf view");
                if (trackAudit.primary.records[slot].empty()) { sceneSubmitted=visit.culled=true; return; }
                native=trackAudit.primary.take(slot);
                if (!native) throw GuestStop("Native leaf binding failed");
            } else {
                if (!read(q+slot*16,range,12) || range[1]>range[2] || !read(q+0x140,&list,4) ||
                    !memory->writable(q+slot*16+4,4) || !memory->writable(q+0x144,12)) return;
                if (range[0]==range[1]) { sceneSubmitted=visit.culled=true; return; }
            }
            fo2scene::Packet packet;
            packet.camera=c.frame.camera;
            packet.lighting=c.lighting;
            packet.shadow=c.shadow;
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
            else {
                FO2_PIPE_SCOPE(Enqueue);
                if (!fo2QueueScene(std::move(packet))) return;
            }
            const auto queued=native ? uint32_t(native->size()) : (range[1]-range[0])/16;
            sceneSubmitted=true;
            if (native) {
                trackAudit.primary.treeReads[slot-10]+=native->size();
                trackAudit.primary.records[slot].clear();
            } else {
                write32(q+slot*16+4,range[0]);
                write32(q+0x144,list);
                write32(q+0x14c,q);
            }
            if (c.number%120==0 && std::getenv("FO2_SCENE_STATS"))
                std::fprintf(stderr,"[FO2 TREES] slot=%u queued=%u draws=%zu extra=%zu batches=%zu\n",slot,queued,draws,extra,batches);
#endif
        } else if (sort) {
            FO2_PIPE_SCOPE(Sorting);
            const bool two=va==0x00554380u,depth=va==0x00554670u;
            const auto q=(two || depth) ? g_esi : arg(4);
            if (trackAudit.primary.owned && q && q==c.queues && !nodeMirror.counted) {
                if (!visibility.prepared ||
                    !trackAudit.produce(read,c.context,g_fpu_cw,c.track,nodeMirror,visibility.camera.projection))
                    throw GuestStop("Native primary queue assembly failed");
#ifdef FO2_OBSERVE_AB
                if (sceneab::rec.file) {
                    sceneab::rec.event(10,c.context,c.frame.camera.data(),64);
                    sceneab::rec.event(11,c.camera,visibility.camera.projection.data(),64);
                    for (unsigned j=0;j<20;++j) sceneab::rec.bucket(j,trackAudit.primary.records[j]);
                }
#endif
                if (audit && audit->active && audit->traceProjectors) auditProjectors(*audit);
                // Collect before the first sort consumes any native records.
                if (fo2_rt_scene_enabled && offcameraFrame.context==c.context &&
                    offcameraFrame.camera==c.camera && offcameraFrame.buckets==q)
                    submitOffcamera(read,&trackAudit.primary.records,&visibility.tree.visible);
            }
            c.slot=c.queues && q==c.queues ? (depth ? g_eax : arg(two ? 4 : 8)) : 20;
#if defined(NFS_R36S)
            if (c.slot<20 && trackAudit.primary.owned && nodeMirror.counted && nodeMirror.queues==q &&
                fo2scene::live() && !fo2scene::unavailable.load())
                sceneSubmitted=sorter.submit(va,c.slot,trackAudit.primary,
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
            FO2_PIPE_SCOPE(Groups);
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
#if defined(NFS_R36S)
            if (!twoPass) sceneGroupProgram=fo2guest::groupProgram(read,c.slot,material);
            const bool snapshot=preview && *preview && c.number==59;
            bool direct=fo2scene::live() && !fo2scene::unavailable.load();
            visit.reason="policy";
            const bool projection=c.slot==4 &&
                (sceneGroupProgram==fo2scene::GroupProgram::ShadowProjection ||
                 sceneGroupProgram==fo2scene::GroupProgram::Modulate);
            const bool window=!twoPass && c.slot==0 && group.world &&
                fo2guest::reflectionOnlyWindow(read,material);
            if (direct && (twoPass || window || (projection && !snapshot)) &&
                (group.world || (c.queues<=UINT32_MAX-0x14f && memory->writable(c.queues+0x14c,4)))) {
                if (twoPass && (material>UINT32_MAX-0x6b || !memory->writable(material+0x14,8) ||
                                !memory->writable(material+0x68,4))) return;
                visit.reason="renderer";
#if defined(FO2_PACKED_ASSETS)
                if (submitNativeGroup(groupFrame,c.queues,twoPass,startedGroup,group.world,visit.failure)) {
                    sceneSubmitted=true;
                    return;
                }
#endif
                return;
            }
            if (twoPass) return;
            if (direct || snapshot) {
                FO2_PIPE_SCOPE(Packets);
                fo2scene::Packet packet;
                static const bool normals=[] {
                    auto mode=std::getenv("FO2_SCENE_NORMALS");
                    return mode && !std::strcmp(mode,"1");
                }();
                if (direct && !normals) {
#ifdef FO2_GLES2
                    fo2host::repeat::Timer materialTime(repeatStats ? &repeatStats->material : nullptr);
#endif
#ifdef FO2_OBSERVE_AB
                    sceneab::material(material,c.slot,c.lighting.valid,packet.material,viewSceneGuest,[&] {
#endif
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
#ifndef FO2_GLES2
                    // Only the HDR material finish uses the name-based environment
                    // class. Keep texture selection and vehicle routing above intact.
                    if (packet.material.baseColor && !packet.material.surface.layered && !packet.material.puddle &&
                        packet.material.part==fo2scene::VehiclePart::None) {
                        packet.material.surface.environment=fo2guest::environmentMaterial(read,material,packet.material.detail!=0,
                            fo2render::materialReuseEnabled() ? &c.environments : nullptr);
                    }
#endif
#ifdef FO2_OBSERVE_AB
                    });
#endif
                    visit.reason="material";
                    direct=packet.material.baseColor!=0;
                    if (!direct && !snapshot) {
                        if (c.slot==0 && group.entries && material<=UINT32_MAX-147) {
                            uint32_t shader[2]{},blend=0,flags=0,wrappers[4]{};
                            if (read(material+140,shader,sizeof shader) && read(material+20,&blend,4) &&
                                read(material+104,&flags,4) &&
                                read(material,wrappers,sizeof wrappers))
                                std::fprintf(stderr,"[FO2 MESH MATERIAL] id=%08x shader=%u family=%u blend=%u flags=%08x wrappers=%08x,%08x,%08x,%08x handles=%08x,%08x,%08x,%08x\n",
                                    material,shader[0],shader[1],blend,flags,wrappers[0],wrappers[1],wrappers[2],wrappers[3],
                                    fo2guest::baseColor(read,material),fo2guest::baseColor(read,material+4),
                                    fo2guest::baseColor(read,material+8),fo2guest::baseColor(read,material+12));
                        }
#if defined(FO2_PACKED_ASSETS)
                        if ((c.slot==1 || c.slot==2 || c.slot==5 || c.slot==7 || c.slot==8) &&
                            (group.world || (c.queues<=UINT32_MAX-0x14f && memory->writable(c.queues+0x14c,4))))
                            sceneSubmitted=submitNativeGroup(c.frame,c.queues,false,startedGroup,group.world,visit.failure);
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
                {
                    FO2_PIPE_SCOPE(Meshes);
#ifdef FO2_STREAM_COST
                    fo2streamcost::local().slot=c.slot;
#endif
                    packet.items.reserve(group.count);
#ifdef FO2_GLES2
                    fo2guest::GroupHeaders headers;
                    fo2guest::GroupMeshes repeated;
                    const bool cacheHeaders=group.count>1 && (!fo2host::pipeline::enabled() ||
                        fo2host::pipeline::local().meshReuse());
#endif
                    for (auto i=group.first;i<c.frame.instances.size();++i) {
                        const auto& instance=c.frame.instances[i];
                        if (direct && packet.material.part!=fo2scene::VehiclePart::None && !instance.transformKey)
                            return; // Only the rigid, transformed vehicle layout is understood.
                        if (direct && !snapshot && instance.world==fo2scene::identity) {
                            auto found=c.track.lookup.find(instance.object);
                            if (found!=c.track.lookup.end()) {
                                const auto& fixed=c.track.meshes[found->second];
                                if (!fixed.tree && fixed.material==material) {
                                    const bool visible=c.track.select(packet.camera,p).visible[found->second];
#ifdef FO2_GLES2
                                    if (repeatStats) {
                                        ++repeatStats->hits;
                                        repeatStats->hidden+=!visible;
                                    }
#endif
                                    if (visible)
                                        packet.items.push_back(fixed.item);
                                    continue;
                                }
                            }
                        }
#ifdef FO2_GLES2
                        const bool canRepeat=cacheHeaders && direct && !snapshot &&
                            !fo2scene::isSpring(packet.material.part);
                        if (canRepeat && repeated.append(packet,instance,i)) {
                            if (fo2host::pipeline::enabled()) {
                                ++fo2host::pipeline::local().meshHits;
                                static thread_local unsigned verified=0;
                                if (verified<512) {
                                    if (!repeated.check(read,instance,i,packet.items.back()))
                                        throw GuestStop("Resident mesh reuse mismatch");
                                    if (++verified==512) std::fprintf(stderr,"[MESH CHECK] resident verified=512\n");
                                }
                            }
                        } else
#endif
                        {
#ifdef FO2_OBSERVE_AB
                            const bool resident=direct && !snapshot && !fo2scene::isSpring(packet.material.part) &&
                                sceneab::delta();
                            if (sceneab::rec.file) {
                                uint32_t meta[]={i,instance.transformKey,material,c.slot};
                                sceneab::rec.event(12,instance.object,meta,sizeof meta);
                                sceneab::rec.event(13,instance.object,instance.world.data(),64);
                            }
                            if (resident && sceneab::reuse(viewSceneGuest,instance,i,packet)) {
                                if (canRepeat) repeated.remember(instance.object,packet);
                            } else {
#endif
                            fo2scene::Mesh mesh;
                            fo2guest::MeshReuse reuse{direct ? &c.streams : nullptr,viewSceneGuest};
#ifdef FO2_GLES2
                            if (cacheHeaders) reuse.headers=&headers;
                            const auto landStart=repeatStats && packet.material.detail ?
                                fo2host::repeat::now() : 0;
#endif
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
#ifdef FO2_GLES2
#ifdef FO2_OBSERVE_AB
                            if (resident) sceneab::remember(viewSceneGuest,instance.object,packet.items.back());
                            if (sceneab::rec.file) sceneab::captureItem(instance.object,packet.items.back());
#endif
                            if (landStart) repeatStats->landTime+=fo2host::repeat::now()-landStart;
                            if (repeatStats) {
                                const uint32_t offset=instance.object-c.track.base;
                                const bool candidate=direct && !snapshot && !instance.transformKey &&
                                    instance.world==fo2scene::identity && c.track.owner &&
                                    instance.object>=c.track.base && offset%52==0 && offset/52<c.track.count;
                                repeatStats->rebuilt(offset,material,packet.material.detail!=0,
                                                     candidate,packet.items.back());
                            }
                            if (canRepeat) repeated.remember(instance.object,packet);
#ifdef FO2_OBSERVE_AB
                            }
#endif
#endif
                        }
                        if (instance.transformKey || packet.material.surface.layered || rim) {
                            auto& item=packet.items.back();
                            item.motionKey=(uint64_t(instance.object)<<32)|instance.transformKey;
                            item.rim=rim;
                        }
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
#ifdef FO2_PACKED_ASSETS
                    const auto packed=c.models.bind(packet,fo2content::verify());
#endif
                    const auto unlitDraws=packet.material.unlit ? packet.items.size() : 0;
                    visit.reason="enqueue";
                    {
                        FO2_PIPE_SCOPE(Enqueue);
                        sceneSubmitted=fo2QueueScene(std::move(packet));
                    }
                    if (sceneSubmitted && unlitDraws && c.number<=3 && std::getenv("FO2_SCENE_STATS"))
                        std::fprintf(stderr,"[FO2 SCENE] unlit_draws=%zu\n",unlitDraws);
                    if (sceneSubmitted) {
                        ++c.queued;
#ifdef FO2_PACKED_ASSETS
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
    if (va==0x557060 || va==0x557320 || va==0x557140)
        if (auto* audit=fo2guest::sceneAudit(); audit && audit->active) ++audit->dependencies.guestGroups;
    observeScene(va,{});
}
