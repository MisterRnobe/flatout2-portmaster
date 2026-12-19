#include "offcamera_draws.h"
#include "scene_loop_audit.h"
// Visible objects and pending world transforms belong to the primary view.
// Only the additional ray-only meshes use the live material callbacks.
extern "C" {
int fo2_rt_scene_enabled=[]{
#if defined(FO2_METAL) && !defined(FO2_IOS)
    const char* water=std::getenv("FO2_RT_WATER"),*scene=std::getenv("FO2_RT_CAR_SCENE");
    return water&&std::strcmp(water,"1")==0&&(!scene||std::strcmp(scene,"0")!=0)?1:0;
#else
    return 0;
#endif
}();
}
struct OffcameraFrame {
    uint64_t frame=0,batchEntries=0;uint32_t context=0,camera=0,buckets=0,kindAtEntry=0;
    bool submitted=false,busy=false,disabled=false,rayOnlyAtEntry=false;
    fo2offcamera::Provenance provenance;
};
static thread_local OffcameraFrame offcameraFrame;
extern "C" int fo2OffcameraRayOnlyDraw(){return int(offcameraFrame.provenance.kind());}
extern "C" void fo2_rt_scene_leave(uint32_t){offcameraFrame.provenance.leave();}
template<class Read>
static void submitOffcamera(Read read,const fo2guest::SceneRecords* pending=nullptr,
        const std::vector<fo2scene::ViewTraversal::Pair>* primary=nullptr);
extern "C" void fo2_rt_scene_enter(uint32_t va){
    auto& f=offcameraFrame;
    if(va==0x004C9DC0u){++f.frame;f.context=f.camera=f.buckets=0;f.submitted=false;f.provenance.reset();return;}
    if(va==0x005A6EF0u){f.provenance.setWorld(0);return;}
    auto read=[](uint32_t address,void* destination,size_t size){if(!memory||!memory->readable(address,size))return false;
        std::memcpy(destination,ptr(address,size),size);return true;};
    auto arg=[&](uint32_t offset){uint32_t value=0;if(g_esp<=UINT32_MAX-offset)read(g_esp+offset,&value,4);return value;};
    if(va==0x005A6F20u){f.provenance.setWorld(arg(4));return;}
    if(va==0x00553CA0u){f.provenance.enter(f.context&&f.buckets&&arg(4)==f.buckets);++f.batchEntries;f.kindAtEntry=f.provenance.kind();f.rayOnlyAtEntry=f.kindAtEntry!=0;}
    if(!fo2RaceSceneVisible()){f.provenance.reset();f.context=f.camera=f.buckets=0;return;}
    if(f.disabled||f.busy)return;
    if(va==0x004C9B80u){
        f.context=arg(4);f.camera=arg(8);f.buckets=0;f.submitted=false;
        uint32_t views=0;if(arg(12)!=0||f.context>UINT32_MAX-0x1bc||!read(f.context+0x1bc,&views,4)||views!=1)f.context=f.camera=0;
        if(f.context)read(f.context+0x1b4,&f.buckets,4); // View zero's bucket array (0x4CA1DC).
        return;
    }
    if(!f.context||!f.camera)return;
    if(va!=0x00553CA0u||f.submitted||!f.buckets||arg(4)!=f.buckets)return;
    submitOffcamera(read);
}

template<class Read>
static void submitOffcamera(Read read,const fo2guest::SceneRecords* pending,
        const std::vector<fo2scene::ViewTraversal::Pair>* primary){
    auto& f=offcameraFrame;
    if(f.disabled||f.submitted||f.busy)return;
    if(pending)f.provenance.enter();
    f.submitted=true;f.busy=true;State saved;saved.save();auto started=std::chrono::steady_clock::now();
    try{
        auto selection=fo2offcamera::select(f.context,f.camera,read,f.buckets,nullptr,pending,primary);
        static thread_local fo2offcamera::Draws draws;
        draws.build(selection,f.camera,read);
        for(const auto& node:selection.nodes) f.provenance.add(node.world,node.partState?2:1);
        auto* audit=fo2guest::sceneAudit();
        fo2guest::NodeMirror::Slots before{},after{};
        if(audit && audit->active && !read(f.buckets,&before,sizeof before))
            throw GuestStop("Cannot snapshot ordinary RT queues");
        unsigned submitted=0;
        auto invoke=[&](uint32_t renderer,uint32_t method,const std::vector<uint32_t>& args) {
            if(args.size()==2 && !f.provenance.kind())
                throw GuestStop("Missing ray-only draw provenance");
            g_ecx=renderer;
            return callGuest(method,args);
        };
        if(!fo2guest::withMaterialCallbacks<false>(read,invoke,[&](auto& callbacks){
            submitted=draws.submit(callbacks);
            return true;
        })) throw GuestStop("Invalid RT material methods");
        if(audit && audit->active) {
            if(!read(f.buckets,&after,sizeof after) || std::memcmp(&before,&after,sizeof before))
                throw GuestStop("Ray-only draws changed ordinary queues");
            audit->dependencies.rtNodes+=draws.mirror.view.nodes.size();
            audit->dependencies.rtDraws+=submitted;
            ++audit->dependencies.rtLists;
        }
        {
            static thread_local unsigned early=0;
            if(f.frame%300==0||early++<3){
                double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
                std::printf("[FO2 RT POPULATION] frame=%llu cars=%u visited=%u visible=%u ray-only-nodes=%zu native-draws=%u hidden=%u distant=%u unsupported=%u parts=%u loose=%u released=%u covered-parts=%u part-meshes=%u prepare=%.3f ms source=%s\n",
                    (unsigned long long)f.frame,selection.cars,selection.visited,selection.visible,selection.nodes.size(),submitted,selection.hidden,selection.distant,selection.unsupported,
                    selection.parts,selection.looseRoots,selection.releasedRoots,selection.coveredParts,selection.partMeshes,ms,pending?"native":"guest");
            }
        }
    }catch(const std::exception& e){f.disabled=true;
        std::fprintf(stderr,"[FO2 RT POPULATION] Further collection disabled: %s\n",e.what());}
    f.provenance.reset();
    saved.load();f.busy=false;
}
static void testOffcameraLiftedScope(){
#if defined(FO2_METAL) && !defined(FO2_IOS)
    auto savedFrame=offcameraFrame;State saved;saved.save();int enabled=fo2_rt_scene_enabled;
    auto physics=lastRacePhysics.load(std::memory_order_relaxed);uint32_t arena=allocate(0x800),bucket=arena+0x500;
    auto restore=[&]{saved.load();offcameraFrame=std::move(savedFrame);fo2_rt_scene_enabled=enabled;
        lastRacePhysics.store(physics,std::memory_order_relaxed);heaps->free(GuestHeaps::process,arena);};
    try{
        std::memset(ptr(arena,0x800),0,0x800);offcameraFrame={};fo2_rt_scene_enabled=1;
        lastRacePhysics.store(std::chrono::steady_clock::now().time_since_epoch().count(),std::memory_order_relaxed);
        if(!fo2InRace())throw GuestStop("Offcamera fixture expected an unpaused physics marker");
        uint32_t node=arena,cam=arena+0x140,model=arena+0x280,batch=arena+0x2d0,list=arena+0x310,items=arena+0x320,buckets=arena+0x380;
        float identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        std::memcpy(ptr(node+0x80,64),identity,64);std::memcpy(ptr(cam+0x80,64),identity,64);float z=4,one=1;
        std::memcpy(ptr(node+0xb8,4),&z,4);std::memcpy(ptr(cam+0x11c,4),&one,4);
        write32(node,0x67ae30);write32(node+0xf0,model);write32(node+0x108,1);write32(model+0x30,list);write32(model+0x34,list+4);write32(list,batch);
        write32(buckets,items);write32(buckets+4,items+16);write32(buckets+8,items+64);write32(items,0x12345678);
        g_ecx=node;callGuest(0x54cd20,{cam,0,buckets});
        if(read32(items)!=0x12345678||read32(buckets+4)!=items+32||read32(items+16)!=batch||read32(items+20)!=node+0x80)
            throw GuestStop("Offcamera lifted mesh did not append its current batch/world after ordinary entries");
        write32(node+0x10,2);callGuest(0x54cd20,{cam,0,buckets});
        if(read32(buckets+4)!=items+32)throw GuestStop("Offcamera lifted mesh ignored authored hidden flag");
        uint32_t parent=arena+0x660;write32(parent+0xc4,node);write32(node+0xc0,parent);
        std::array<uint8_t,64> beforeWorld{};std::memcpy(beforeWorld.data(),ptr(node+0x80,64),64);
        g_edx=node;callGuest(0x54d040,{});
        if(read32(parent+0xc4)||read32(node+0xc0)||read32(node+0xc8)||read32(node+0x10)!=2||std::memcmp(beforeWorld.data(),ptr(node+0x80,64),64))
            throw GuestStop("Detached node unlink changed its world/flags or retained its parent");
        write32(node+0x10,0);z=6;std::memcpy(ptr(node+0xb8,4),&z,4);g_ecx=node;callGuest(0x54cd20,{cam,0,buckets});
        if(read32(buckets+4)!=items+48||read32(items+32)!=batch||read32(items+36)!=node+0x80||read32(items+40)!=0x40c00000u||read32(items+44)!=read32(node+0xc))
            throw GuestStop("Detached mesh did not enqueue its fresh independent transform");
        g_ecx=saved.ecx;g_edx=saved.edx;
        offcameraFrame.context=arena;offcameraFrame.camera=cam;offcameraFrame.buckets=bucket;offcameraFrame.submitted=true;
        offcameraFrame.provenance.add(0x123400,2);offcameraFrame.provenance.setWorld(0x123400);
        callGuest(0x00553CA0u,{bucket,0});
        if(offcameraFrame.batchEntries!=1||!offcameraFrame.rayOnlyAtEntry||offcameraFrame.kindAtEntry!=2||fo2OffcameraRayOnlyDraw())
            throw GuestStop("Lifted offcamera entry/return scope failed (full guest rebuild required)");
        State after;after.save();
        if(after.eax!=saved.eax||after.ecx!=saved.ecx||after.esp!=saved.esp||after.ebp!=saved.ebp||after.ebx!=saved.ebx||after.esi!=saved.esi||after.edi!=saved.edi||
           std::memcmp(after.flags,saved.flags,sizeof saved.flags)||std::memcmp(after.xmm,saved.xmm,sizeof saved.xmm)||std::memcmp(after.st,saved.st,sizeof saved.st))
            throw GuestStop("Offcamera lifted callbacks changed caller CPU state");
        restore();std::puts("[FO2 RT POPULATION CHECK] lifted mesh append/unlink/fresh detached transform, ordinary-entry priority, hidden flags, CPU/stack and typed ray-only cleanup passed");
    }catch(...){restore();throw;}
#endif
}
