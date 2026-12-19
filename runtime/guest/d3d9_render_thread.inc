// Guest-side ABI translation and the render FIFO. Asynchronous draws,
// transfers, state changes and presentation use native commands. Guest
// pointers are resolved or copied before submission. Queries requiring
// immediate results still use the synchronous compatibility dispatcher.
// The guest may build one frame ahead.
#if defined(NFS_R36S)
#include "../compat/geometry_window.h"
#include "group_execution.h"
#include "../scene/opaque_order.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <exception>
#include <functional>
#include <pthread.h>
extern "C" void d3d9NoteGameThread();

namespace rt {
using namespace fo2render::fifo;

// Ring of queued calls (FO2_QUEUE_BITS, default 16: 65536 calls). A ring small enough for the L2 (12 bits)
// was measured in Alien Shooter 2: the cache misses on the stores went, but the game thread then waited on a
// full ring (sched_yield) for more than it saved.
const uint32_t queueSize=[]{const char* e=std::getenv("FO2_QUEUE_BITS");int b=e?std::atoi(e):16;return 1u<<(b<10?10:b>16?16:b);}();
Cmd* queue=nullptr;
std::atomic<uint32_t> head{0},tail{0};
std::atomic<bool> running{false},sleeping{false};
std::mutex wakeMutex;std::condition_variable wakeCv;     // producer -> render thread
std::mutex doneMutex;std::condition_variable doneCv;     // render thread -> producer (sync results, Present)
std::atomic<uint64_t> presentsQueued{0},presentsDone{0};
std::thread worker;
bool enabled=false;

struct Arena {std::vector<uint8_t> buf;size_t used=0;};
Arena arenas[2];
fo2render::MaterialPages materialPages[2];
fo2render::MaterialPass materialScratch;
const bool compactMaterials=std::getenv("FO2_FIFO_BASELINE")==nullptr;
int arenaIndex=0;
// Stable addresses while the previous frame is consumed. Release after the
// existing Present fence, even for groups that never emitted a draw.
struct SceneGroup {
    fo2scene::Submission submission;
    fo2scene::PostGate* post;
    fo2render::RasterPassRef pass;
    mutable bool firstSeed=false; // consumer writes, audit reads after Present
};
std::deque<SceneGroup> sceneGroups[2];
std::vector<fo2scene::Snapshot> uploadPins[2];
std::vector<std::shared_ptr<BackendTexture>> texturePins[2];
fo2scene::PostGate postGates[2];
fo2guest::PassAudit passAudit;
fo2guest::FrameMemory frameMemory;
const bool auditPasses=std::getenv("FO2_AUDIT_LOOPS")!=nullptr;
unsigned long long uploadSequence=0;
bool postFailed=false;

using fo2guest::NativeBinding;
using fo2guest::Shadow;
Shadow* shadow=nullptr;
NativeBinding<BackendSurface> colorBinding,depthBinding;
// The lifted save/restore pair has one slot. Keep both views alive until
// the consumer finishes the frame, even when either is rebound immediately.
struct SavedTargets {
    std::shared_ptr<BackendSurface> color,depth;
};
SavedTargets savedTargets;
D3DVIEWPORT9 viewportShadow{};
bool viewportKnown=false;
fo2render::Scissor scissorShadow{};
bool scissorKnown=false,scissorEnabledKnown=false,scissorEnabled=false;
fo2render::RasterPassCache meshPasses;
fo2render::MaterialChecks materialChecks;
unsigned meshQueries=0,meshChecks=0; // Producer and consumer respectively.
std::vector<SavedTargets> targetPins[2];
void resetBindings() {
    meshPasses.invalidate();
    viewportKnown=scissorKnown=scissorEnabledKnown=false;
    savedTargets={};
    colorBinding={};
    depthBinding={};
    if (shadow) { shadow->buffers={}; shadow->clearResources(); }
}
// Keep scalar payloads and stream layout across synchronous calls.
void forgetShadow(){
    if(!shadow){shadow=new Shadow{};return;}
    Shadow& s=*shadow;
    std::memset(s.rsValid,0,sizeof s.rsValid);std::memset(s.ssValid,0,sizeof s.ssValid);
    s.clearResources();s.buffers.invalidate();
    std::memset(s.vscValid,0,sizeof s.vscValid);std::memset(s.pscValid,0,sizeof s.pscValid);
}
uint64_t filtered=0;
// State blocks and the viewport: which blocks hold one (CreateStateBlock(ALL), or a SetViewport recorded
// between Begin/EndStateBlock) and the value their Capture took, so Apply keeps the shadow known.
struct BlockViewport {bool has=false,known=false;D3DVIEWPORT9 value{};};
std::unordered_map<uint32_t,BlockViewport> blockViewports;
bool recordingBlock=false;BlockViewport recorded;


void drain();
void* allocateData(size_t bytes){
    Arena& a=arenas[arenaIndex];
    if(a.buf.empty())a.buf.resize(8u<<20);  // never used: nothing points into it yet
    if(bytes>std::numeric_limits<size_t>::max()/2 || a.used>std::numeric_limits<size_t>::max()-15)
        throw std::runtime_error("D3D9 command arena allocation overflow");
    size_t at=(a.used+15)&~size_t(15);
    // Full: let the render thread consume everything queued (both arenas), then reuse/grow this one.
    if(at>a.buf.size()||bytes>a.buf.size()-at){
        if (auditPasses) {
            frameMemory.sample(a.used,arenas[arenaIndex^1].used);
            ++frameMemory.rollovers;
        }
        drain();at=0;a.used=0;if(bytes>a.buf.size())a.buf.resize(bytes*2);
    }
    a.used=at+bytes;return a.buf.data()+at;
}
const void* copyData(const void* src,size_t bytes){
    if(!src||!bytes)return src;
    void* data=allocateData(bytes);std::memcpy(data,src,bytes);return data;
}
void copyPair(Cmd& c,const void* first,size_t firstBytes,const void* second,size_t secondBytes){
    auto pair=fo2render::copyPayloadPair(allocateData,first,firstBytes,second,secondBytes);
    c.p0=pair.first;c.p1=pair.second;
}

// Sync calls and Present are notified (the render thread sets the flag, then takes doneMutex and notifies),
// so their waits block for real (the 50 ms timeout is only a safety net); waking every millisecond cost
// the game thread ~3% of its CPU in futex calls while it waited for Present. drain() is not notified: polls.
extern "C" void nfsWaitAdd(int kind,uint64_t ns);
extern "C" void nfsEmulatePace();
extern "C" void nfsSetPaceOnGameThread(bool on);
void waitDone(const std::function<bool()>& ready,int pollMs=50,int waitKind=-1){
    if(ready())return;
    const auto t0=std::chrono::steady_clock::now();
    for(int i=0;i<64&&!ready();++i)std::this_thread::yield();
    if(!ready()){
        std::unique_lock<std::mutex> l(doneMutex);
        while(!ready())doneCv.wait_for(l,std::chrono::milliseconds(pollMs));
    }
    if(waitKind>=0)nfsWaitAdd(waitKind,std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-t0).count());
}
void wake(){if(sleeping.load(std::memory_order_acquire)){std::lock_guard<std::mutex> l(wakeMutex);wakeCv.notify_one();}}
// Wake-ups are batched: one per 256 queued calls, or at once for calls the guest waits on (Present,
// synchronous calls, drains). Waking the render thread for every call cost a futex syscall per call
// (~1/3 of the game thread's CPU); a sleeping render thread also re-checks every millisecond.
void publish(const Cmd& c,bool urgent,uint8_t rayOnly,fo2render::MaterialRun prefix={}){
    switch (c.op) {
    case OpStateUpdate: {
        const auto field=c.load<fo2render::StateUpdate>().field;
        if (field==fo2render::StateField::ColorTarget || field==fo2render::StateField::DepthTarget)
            meshPasses.invalidate();
        break;
    }
    case OpPresent: case OpClear: case OpTransfer: case OpTextureCopy:
    case OpFunction: case OpStateBlock: case OpRelease:
        meshPasses.invalidate();
        break;
    default: break;
    }
    // Publication order, including uploads embedded in object packets.
    if (c.op==OpScene && c.detail==ObjectScene) {
        const auto& group=*static_cast<const fo2render::GroupPacket*>(c.p0);
        uploadSequence+=group.uploads.size();
        if (auditPasses) {
            (group.publishState ? passAudit.groups : passAudit.singles).add(group);
            frameMemory.add(group);
        }
    } else if (c.op==OpBufferUpdate || c.op==OpTexUpload || c.op==OpSurfaceUpload || c.op==OpBlockChain)
        ++uploadSequence;
    else if (auditPasses && c.op==OpScene) ++passAudit.meshes;
    uint32_t h=head.load(std::memory_order_relaxed);
    while(h-tail.load(std::memory_order_acquire)>=queueSize){wake();std::this_thread::yield();}
    // The ring (5 MB) is far larger than the caches, so every slot is a miss: the slots a few calls ahead are fetched for
    // writing now (push was 6% of the game thread in a race). The render thread does the same for reading (loop).
    {const char* ahead=reinterpret_cast<const char*>(&queue[(h+4)&(queueSize-1)]);__builtin_prefetch(ahead,1,3);__builtin_prefetch(ahead+64,1,3);}
    auto& dst=queue[h&(queueSize-1)];
    dst=c;
    dst.rayOnly=rayOnly;
    if (prefix.count) {
        dst.material=prefix.fields;
        dst.materialCount=uint8_t(prefix.count);
    }
    head.store(h+1,std::memory_order_release);
    if(urgent||((h+1)&255u)==0)wake();
}
// Reserve before collecting any constants. Arena rollover calls drain(),
// which must publish the pending prefix before its bytes can be reused.
struct PendingPass {
    fo2render::MaterialPass* pass=nullptr;
    fo2render::CommandContext* context=nullptr;
    uint8_t rayOnly=0;
};
PendingPass pendingPass;
bool materialPacketsEnabled() {
    static const bool enabled=[] {
        const auto* flag=std::getenv("FO2_EFFECT_PASSES");
        return !flag || std::strcmp(flag,"0");
    }();
    return enabled;
}
struct RegisterStats {
    unsigned transforms=0,vector=0,stunt=0,rejected=0,verified=0,mismatch=0;
} registerStats;
struct MaterialRegisterStats {
    unsigned vertex=0,pixel=0,lighting=0,tint=0,declined=0,verified=0,mismatch=0;
} materialRegisterStats;
struct MaterialRegisterProbe {
    fo2guest::MaterialRegisters bank{};
    uint32_t device=0,descriptor=0;
    unsigned calls=0;
    bool matched=true;

    void observe(uint32_t method,const uint32_t* args) {
        const bool ps=bank.sendPixel && calls==0;
        ++calls;
        matched=matched && method==(ps ? 109u : 94u) && args[0]==device &&
            args[1]==(ps ? 2u : 16u) && args[2]==(ps ? bank.pixelAddress : bank.vertexAddress) &&
            args[3]==(ps ? 1u : 7u) && !std::memcmp(pointer(args[2]),
                ps ? bank.pixel.data() : bank.vertex.data(),ps ? 16 : 112);
    }
};
thread_local MaterialRegisterProbe materialProbe;
struct RegisterProbe {
    // Present only for direct game-side constant producers.
    uint32_t device=0;
    uint64_t registers=0;
    unsigned calls=0;
    bool matched=false;
    fo2guest::EffectRegisters bank{};
};
thread_local RegisterProbe registerProbe;
struct PassStats {
    unsigned packets=0,fields=0,barriers=0,captures=0,restores=0,binds=0;
    unsigned draw=0,scene=0,state=0,local=0,ended=0,localDraws=0,rawLocal=0;
};
PassStats passStats;
fo2render::MaterialRun sealMaterialWrites(bool barrier) {
    auto* pass=pendingPass.pass;
    pendingPass={};
    if (!pass || !pass->count) return {};
    ++passStats.packets;
    passStats.fields+=pass->count;
    passStats.barriers+=barrier;
    if (compactMaterials) return materialPages[arenaIndex].store(*pass);
    return {pass->fields.data(),pass->count};
}
// A scope is opened only after PackedGroup::prepare. Any other FIFO
// operation is a barrier: the consumer must observe the group's prefix
// before synchronous reads, retirement, or recycling the frame arena.
fo2guest::GroupBuilder groupPages[2];
fo2guest::SingleObjects singlePages[2];
fo2guest::MaterialScope materialScope;
fo2render::CommandContext* groupContext=nullptr;
uint8_t groupRayOnly=0;
fo2scene::MaterialTraversal groupTraversal=fo2scene::MaterialTraversal::Ordinary;
struct GroupStats {
    unsigned groups=0,packets=0,steps=0,draws=0,uploads=0,materials=0;
    unsigned objects=0,meshes=0,singles=0,inheritedGeometry=0;
} groupStats;
void sealGroup() {
    auto packet=groupPages[arenaIndex].seal(groupTraversal);
    if (!packet) return;
    Cmd c{};
    c.op=OpScene;
    c.detail=ObjectScene;
    c.context=groupContext;
    c.p0=packet;
    publish(c,false,groupRayOnly);
    ++groupStats.packets;
    groupStats.steps+=packet->inputs;
    if (fo2scene::coverage::inventory())
        for (const auto& object:packet->objects) groupStats.objects+=object.range.triangles!=0;
}
struct MaterialDraw {
    const fo2scene::MaterialBatch& batch;
    const fo2guest::DriverPalette* palette;
};
void addGroupStep(const MaterialDraw& draw) {
    groupPages[arenaIndex].append(draw.batch,materialScope.publish(arenaIndex),draw.palette);
}
template<class T> void addGroupStep(const T& step) {
    auto& pages=groupPages[arenaIndex];
    pages.append(step);
}
bool inGroup(fo2render::CommandContext* context,uint8_t rayOnly) {
    return groupContext && groupContext==context && groupRayOnly==rayOnly && !recordingBlock;
}
void flushMaterialWrites(bool barrier=false) {
    auto p=pendingPass;
    auto run=sealMaterialWrites(barrier);
    if (!run.count) return;
    if (inGroup(p.context,p.rayOnly)) {
        addGroupStep(run);
        ++groupStats.materials;
        return;
    }
    if (groupContext) sealGroup();
    Cmd packet{};
    packet.context=p.context;
    packet.op=OpMaterialPass;
    publish(packet,false,p.rayOnly,run);
}
template<class T> bool appendGroup(fo2render::CommandContext* context,const T& step) {
    if (!groupContext || !inGroup(context,uint8_t(fo2OffcameraRayOnlyDraw()))) return false;
    if (pendingPass.pass) flushMaterialWrites(true);
    addGroupStep(step);
    return true;
}
void groupBarrier() {
    if (pendingPass.pass) flushMaterialWrites(true);
    if (groupContext) sealGroup();
}
void beginGroup(fo2render::CommandContext* context) {
    if (groupContext) throw std::logic_error("Nested material group");
    flushMaterialWrites(true);
    groupContext=context;
    groupRayOnly=uint8_t(fo2OffcameraRayOnlyDraw());
    ++groupStats.groups;
}
void endGroup() {
    groupBarrier();
    groupContext=nullptr;
    groupTraversal=fo2scene::MaterialTraversal::Ordinary;
}
void prepareMaterialWrites(fo2render::CommandContext* context) {
    if (!context || recordingBlock || !materialPacketsEnabled()) return;
    if (pendingPass.pass && pendingPass.context==context &&
        pendingPass.rayOnly==fo2OffcameraRayOnlyDraw() &&
        pendingPass.pass->count<pendingPass.pass->fields.size()) return;
    flushMaterialWrites();
    auto* pass=&materialScratch;
    if (compactMaterials) pass->count=0;
    else pass=new(allocateData(sizeof(fo2render::MaterialPass))) fo2render::MaterialPass{};
    pendingPass={pass,context,uint8_t(fo2OffcameraRayOnlyDraw())};
}
void push(const Cmd& c,bool urgent=false) {
    if (groupContext) groupBarrier();
    if (c.op==OpScene && c.detail==MeshScene) ++groupStats.meshes;
    const auto rayOnly=uint8_t(fo2OffcameraRayOnlyDraw());
    if (pendingPass.pass) {
        if (compactMaterials && !urgent && !recordingBlock &&
            canPrefix(c,pendingPass.context,pendingPass.rayOnly,rayOnly)) {
            auto run=sealMaterialWrites(true);
            if (run.count) {
                if (c.op==OpDraw) ++passStats.draw;
                else if (c.op==OpScene) ++passStats.scene;
                else ++passStats.state;
            }
            publish(c,false,rayOnly,run);
            return;
        }
        flushMaterialWrites(true);
    }
    publish(c,urgent,rayOnly);
}
// Transfer the handle's single owner to the FIFO after its last use.
void retireQueued(uint32_t handle){
    retireGuestObject(handle,[](GraphicsObject* native,std::shared_ptr<void> storage){
        Cmd c{};c.op=OpRelease;
        if (storage) {
            // Previous commands borrow the storage. The arena outlives this
            // command, including a drain on arena rollover.
            using Owner=std::shared_ptr<void>;
            c.obj=new(allocateData(sizeof(Owner))) Owner(std::move(storage));
            c.retire=[](void* owner){static_cast<Owner*>(owner)->~Owner();};
        } else {
            c.obj=native;
            c.retire=[](void* object){static_cast<GraphicsObject*>(object)->release();};
        }
        push(c);
    });
}
// Upload spans belong to the guest heap. Only the producer can recycle them,
// after the consumer has finished the command (including any decode worker).
struct PendingMip { uint32_t end,guest,bytes; };
std::deque<PendingMip> pendingMips;
uint32_t pendingMipBytes=0;
void reclaimMips() {
    if (pendingMips.empty()) return;
    const auto done=tail.load(std::memory_order_acquire);
    while (!pendingMips.empty() && uint32_t(done-pendingMips.front().end)<0x80000000u) {
        const auto span=pendingMips.front();
        pendingMips.pop_front();
        pendingMipBytes-=span.bytes;
        freeGuest(span.guest);
    }
}
void drain(){
    meshPasses.invalidate();
    groupBarrier();
    uint32_t target=head.load(std::memory_order_relaxed);
    wake();
    waitDone([&]{return tail.load(std::memory_order_acquire)==target;},1);
    reclaimMips();
    // Long loading sequences can drain the arena without presenting.
    materialPages[arenaIndex].reset();
    groupPages[arenaIndex].reset();
    singlePages[arenaIndex].reset();
    materialScope.reset(arenaIndex);
}
// ---- DXT decoding on worker threads ----
// The GPU samples no DXT format here, so every DXT level is decoded to RGBA on the CPU before it is uploaded. That
// ran on the render thread, one level after another (~4900 levels at the race load; ~0.6 ms per upload on the
// device, decode included). Levels are now decoded by NFSU2_DECODE_THREADS workers (default 2; 0 = on the render
// thread as before) from the moment the game unlocks them. When the upload command comes up, the render thread takes
// the finished pixels, decodes the level itself if no worker has started it, or else waits for that worker.
struct DecodeJob {
    uint32_t mode,width,height;const uint8_t* raw;size_t size;  // raw: the level's bytes in the frame arena
    std::vector<uint8_t> pixels;   // RGBA8
    fo2render::PixelTarget target;
    bool done=false;bool started=false;  // under DecodePool::mutex
    // Unlike the native wrapper, the guest handle may retire before execution.
    std::shared_ptr<CompressedTexture> shadow;
    bool submitted=false;
    std::exception_ptr error;
};
class DecodePool {
    std::mutex mutex;std::condition_variable workAvailable,jobFinished;
    std::deque<DecodeJob*> queued;std::vector<std::thread> workers;
    bool stopping=false;
    static void decode(DecodeJob& job){
        job.pixels=texturePixels(job.mode,job.width,job.height,job.raw,job.size);
    }
    void work(){
        pthread_setname_np(pthread_self(),"dxt-decode");
        std::unique_lock<std::mutex> lock(mutex);
        for(;;){
            workAvailable.wait(lock,[&]{return stopping || !queued.empty();});
            if(queued.empty())return;
            DecodeJob* job=queued.front();queued.pop_front();job->started=true;
            lock.unlock();
            try { decode(*job); }
            catch (...) { job->error=std::current_exception(); }
            lock.lock();
            job->done=true;jobFinished.notify_all();
        }
    }
public:
    ~DecodePool(){stop();}
    // The render worker has already consumed every submitted job at stop.
    void stop(){
        if(workers.empty())return;
        {std::lock_guard<std::mutex> lock(mutex);stopping=true;}
        workAvailable.notify_all();
        for(auto& worker:workers)worker.join();
        workers.clear();
        stopping=false;
    }
    bool idle(){
        std::lock_guard<std::mutex> lock(mutex);
        return workers.empty() && queued.empty();
    }
    bool enabled(){
        static const unsigned threads=[]{const char* e=std::getenv("NFSU2_DECODE_THREADS");return e?unsigned(std::atoi(e)):2u;}();
        if(workers.empty())
            for(unsigned i=0;i<threads&&i<4;++i)workers.emplace_back([this]{work();});
        return threads!=0;
    }
    void submit(DecodeJob* job){{std::lock_guard<std::mutex> lock(mutex);queued.push_back(job);}workAvailable.notify_one();}
    // Waits until a submitted job is decoded (render thread).
    void finish(DecodeJob* job){
        std::unique_lock<std::mutex> lock(mutex);
        if(!job->started){  // still queued: decode it here rather than wait behind other levels
            queued.erase(std::find(queued.begin(),queued.end(),job));job->started=true;
            lock.unlock();decode(*job);lock.lock();job->done=true;
        }
        jobFinished.wait(lock,[&]{return job->done;});
        if(job->error)std::rethrow_exception(job->error);
    }
};
DecodePool decodePool;
uint64_t statSyncs=0;
struct BindingStats { unsigned vertices=0,indices=0,elided=0; };
BindingStats bindingStats;
struct StateStats { unsigned direct=0,noTable=0,noSlot=0,tableHits=0,tableMisses=0,otherHandles=0,texture=0,constants=0,program=0,pipeline=0,legacy=0,blocks=0,directBlocks=0,cached=0,reads=0; };
StateStats stateStats;
struct ReferenceStats { unsigned added=0,released=0,shortcut=0,finalRelease=0; };
ReferenceStats referenceStats;
struct ResourceStats { unsigned buffers=0,textures=0,locks=0,unlocks=0,rects=0,uploads=0,slow=0,groupWrites=0;
    unsigned mipBegins=0,mipEnds=0,orderedMaps=0,mipReads=0,pinnedMips=0,copiedMips=0;
    uint64_t pinnedBytes=0;
};
ResourceStats resourceStats;
struct SurfaceStats { unsigned queries=0,levels=0,locks=0,copies=0,targets=0,transfers=0,slow=0,targetPairs=0,mipTargets=0,cubeTargets=0;
    unsigned levelCounts=0,extents=0,textureCopies=0;
};
SurfaceStats surfaceStats;
void dropSurfaceShadows(uint32_t parent);
void submitFunction(std::function<void()> fn,bool invalidate){
    if(!enabled){fn();return;}
    if(invalidate)forgetShadow();
    SyncSlot slot;slot.fn=std::move(fn);
    Cmd c{};c.op=OpFunction;c.sync=&slot;push(c,true);
    waitDone([&]{return slot.done.load(std::memory_order_acquire);});
    if(slot.error)std::rethrow_exception(slot.error);
}

void runOnRenderThread(std::function<void()> fn){submitFunction(std::move(fn),true);}

void finishPresent() {
    presentsDone.fetch_add(1,std::memory_order_release);
    {std::lock_guard<std::mutex> l(doneMutex);}
    doneCv.notify_all();
}
struct BlockUpload {
    std::shared_ptr<fo2render::PixelStorage> target;
    std::shared_ptr<CompressedTexture> shadow;
    std::vector<std::vector<uint8_t>> levels,astc;
};
void exec(const Cmd& c,const fo2scene::PreparedGeometry* prepared=nullptr){
    fo2render::RayOnlyScope rayOnly(c.rayOnly);
    if (c.materialCount) backendMaterialPass(c.context,{c.material,c.materialCount});
    switch(c.op){
    case OpPresent:
        if (auditPasses && (presentsDone.load()+1)%120==0) {
            std::fprintf(stderr,"[FO2 MESH PASS] frame=%llu checked=%u\n",
                         (unsigned long long)presentsDone.load()+1,meshChecks);
            std::fprintf(stderr,"[FO2 PROJECTION PASS] frame=%llu shadow=%u modulate=%u\n",
                         (unsigned long long)presentsDone.load()+1,materialChecks.shadow,materialChecks.modulate);
            std::fprintf(stderr,"[FO2 TWO PASS CHECK] frame=%llu reverse=%u forward=%u\n",
                         (unsigned long long)presentsDone.load()+1,materialChecks.reverse,materialChecks.forward);
            std::fprintf(stderr,"[FO2 DRIVER CHECK] frame=%llu drivers=%u masks=%u poses=%u bones=%u\n",
                         (unsigned long long)presentsDone.load()+1,materialChecks.drivers,materialChecks.masks,
                         materialChecks.poses,materialChecks.bones);
            std::fprintf(stderr,"[FO2 GROUP CHECK] frame=%llu checked=%u fallback=%u published=%u rasterKeys=%u samplerKeys=%u\n",
                         (unsigned long long)presentsDone.load()+1,materialChecks.grouped,materialChecks.groupFallbacks,
                         materialChecks.publications,materialChecks.rasterKeys,materialChecks.samplerKeys);
            std::fprintf(stderr,"[FO2 SINGLE CHECK] frame=%llu checked=%u fallback=%u\n",
                         (unsigned long long)presentsDone.load()+1,materialChecks.singles,materialChecks.singleFallbacks);
            std::fprintf(stderr,"[FO2 SCREEN CHECK] frame=%llu frontend=%u hud=%u overlays=%u visibility=%u\n",
                         (unsigned long long)presentsDone.load()+1,materialChecks.frontend,materialChecks.hud,
                         materialChecks.overlays,materialChecks.visibility);
            std::fprintf(stderr,"[FO2 SPRITE CHECK] frame=%llu candidates=%u sprites=%u additive=%u alpha=%u strips=%u\n",
                         (unsigned long long)presentsDone.load()+1,materialChecks.candidates,materialChecks.sprites,
                         materialChecks.additive,materialChecks.alpha,materialChecks.strips);
            std::fprintf(stderr,"[FO2 WATER CHECK] frame=%llu checked=%u pools=%u bases=%u\n",
                         (unsigned long long)presentsDone.load()+1,materialChecks.water,materialChecks.pools,materialChecks.bases);
            materialChecks={};
            meshChecks=0;
        }
        backendPresent(c.context);
        // A non-strict target mismatch must not disable later frames.
        fo2scene::unavailable.store(false);
        finishPresent();
        break;
    case OpClear:
        backendClear(c.context,c.load<fo2render::ClearRegion>(),static_cast<const fo2render::Scissor*>(c.p0));
        break;
    case OpTransfer:
        if (!backendTransfer(c.load<fo2render::SurfaceTransfer>(),static_cast<BackendSurface*>(c.obj),
                                   static_cast<BackendSurface*>(c.obj2)))
            throw std::runtime_error("Invalid queued surface transfer");
        break;
    case OpTextureCopy:
        if (!backendCopyTexture(static_cast<BackendTexture*>(c.obj),static_cast<BackendTexture*>(c.obj2)))
            throw std::runtime_error("Invalid queued texture copy");
        break;
    case OpDraw:
        backendSubmit(c.context,c.load<fo2render::DrawPacket>(),c.p0,c.p1,
                      c.sampling);
        break;
    case OpStateUpdate: {
        backendApplyState(c.context,c.load<fo2render::StateUpdate>());
        break;
    }
    case OpScene: {
        const SceneGroup* mesh=c.detail==MeshScene ? static_cast<const SceneGroup*>(c.p0) : nullptr;
        fo2scene::seededPost=false;
        const bool ok=mesh
            ? fo2DrawScene(c.context,fo2render::MeshPacket{&mesh->submission,prepared,mesh->pass->inputs})
            : fo2guest::executeObjects(c.context,*static_cast<const fo2render::GroupPacket*>(c.p0),
                                       auditPasses ? &materialChecks : nullptr);
        if (ok) {
            if (mesh && auditPasses) ++meshChecks;
            if (mesh && fo2scene::seededPost) {
                if (auditPasses && !mesh->post->seeded) mesh->firstSeed=true;
                mesh->post->seeded=true;
            }
        } else if (!fo2scene::unavailable.exchange(true))
            std::fprintf(stderr,"[FO2 NATIVE] Incompatible render target, restoring guest pass loop\n");
        break;
    }
    case OpRelease:c.retire(c.obj);break;
    case OpBufferUpdate:
        fo2render::GroupUpload{static_cast<BackendGeometry*>(c.obj),c.p0,c.a[0],c.a[1],c.detail!=0}.apply();
        break;
    case OpBlockChain: {
        std::unique_ptr<BlockUpload> upload(static_cast<BlockUpload*>(c.obj));
        // Preserve the level allocations visible to concurrent size queries.
        for (size_t i=0;i<upload->levels.size();++i) {
            const auto& src=upload->levels[i];
            auto& dst=upload->shadow->data.at(i);
            if (src.size()!=dst.size()) throw std::runtime_error("Invalid BC level");
            std::memcpy(dst.data(),src.data(),src.size());
        }
        if (!upload->target->uploadBlocks(std::move(upload->astc)))
            throw std::runtime_error("Invalid compressed chain upload");
        break;
    }
    case OpTexUpload:
    case OpSurfaceUpload: {
        if (c.obj2) {
            std::unique_ptr<DecodeJob> job(static_cast<DecodeJob*>(c.obj2));
            if(job->submitted)decodePool.finish(job.get());
            const auto& target=job->target;
            auto& raw=job->shadow->bytes(0,target.level);
            std::memcpy(raw.data(),job->raw,job->size);
            const uint32_t w=job->width,h=job->height;
            auto pixels=!job->pixels.empty() ? std::move(job->pixels) : texturePixels(job->mode,w,h,raw.data(),raw.size());
            if (!target.storage->uploadRGBA(target.level,w,h,pixels.data(),pixels.size()))
                throw std::runtime_error("Invalid decoded texture upload");
        } else {
            std::unique_ptr<fo2render::PixelTarget> target(static_cast<fo2render::PixelTarget*>(c.obj));
            const fo2render::PixelUpload payload{c.p0,c.a[1],c.a[2],c.a[3],c.a[4]};
            const bool ok=c.a[5] ? target->storage->uploadRows(target->face,target->level,
                                     {c.a[5]-1,c.a[6],payload.rowBytes,payload.rows},payload)
                                 : target->upload(payload);
            if (!ok)
                throw std::runtime_error("Invalid pixel upload target");
        }
        break;
    }
    case OpMaterialPass:
        // Standalone material writes were applied before dispatch.
        break;
    case OpStateBlock: {
        const auto action=fo2render::BlockAction(c.detail);
        backendStateBlock(c.context,c.snapshot,action,fo2render::StateScope(c.a[0]));
        break;
    }
#ifdef FO2_IOS
    case OpCarProbeCamera:
        fo2render::setCarProbeCamera(*static_cast<const fo2render::CarProbeCamera*>(c.p0));break;
#endif
    case OpFunction:{SyncSlot& s=*c.sync;
        try{s.fn();}catch(...){s.error=std::current_exception();}
        s.done.store(true,std::memory_order_release);{std::lock_guard<std::mutex> l(doneMutex);}doneCv.notify_all();break;}
    }
}
void loop(){
    pthread_setname_np(pthread_self(),"render");
    GeometryWindow geometry;
    fo2scene::OpaqueOrder order;
    fo2scene::OpaqueStats sortStats;
    // The cube capture has its own camera and a bounded draw list.
    const auto* opaque=std::getenv("FO2_SORT_OPAQUE");
    const bool sort=opaque && !std::strcmp(opaque,"1") && !std::getenv("FO2_SCENE_CUBE");
    const bool cull=std::getenv("FO2_CULL_BASELINE")==nullptr;
    const auto* inventory=std::getenv("FO2_PASS_INVENTORY");
    const bool audit=inventory && !std::strcmp(inventory,"1");
    struct WindowStats {
        uint32_t windows=0,packets=0,grouped=0,maximum=0,issued=0;
    } stats;
    while(running.load(std::memory_order_acquire)){
        uint32_t t=tail.load(std::memory_order_relaxed);
        const auto published=head.load(std::memory_order_acquire);
        if(t==published){
            std::unique_lock<std::mutex> l(wakeMutex);sleeping.store(true,std::memory_order_seq_cst);
            if(t==head.load(std::memory_order_seq_cst)){
                const auto t0=std::chrono::steady_clock::now();
                wakeCv.wait_for(l,std::chrono::milliseconds(1));
                nfsWaitAdd(4,std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-t0).count());
            }
            sleeping.store(false,std::memory_order_relaxed);
            continue;
        }
        {const char* ahead=reinterpret_cast<const char*>(&queue[(t+4)&(queueSize-1)]);__builtin_prefetch(ahead,0,3);__builtin_prefetch(ahead+64,0,3);}
        const Cmd& c=queue[t&(queueSize-1)];
        // FO2_RT_PROF=1: wall time of each queued command by kind, to find where this thread blocks in the driver
        static const bool prof=[]{const char* e=std::getenv("FO2_RT_PROF");return e&&e[0]=='1';}();
        const uint16_t pop=c.op,pmethod=c.detail;
        const auto p0=prof?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point();
        uint32_t consumed=1;
        try {
            if (c.op==OpScene && c.detail==MeshScene) {
                const auto n=GeometryWindow::span(queue,queueSize-1,t,published);
                auto source=[&](uint32_t i)->const Cmd& { return queue[(t+i)&(queueSize-1)]; };
                const bool plan=n>=4 && !c.rayOnly && (sort || audit);
                const auto moves=sortStats.moves;
                if (plan) order.build(n,[&](unsigned i)->const fo2scene::Submission* {
                    const auto& cmd=source(i);
                    if (cmd.materialCount) return nullptr;
                    return &static_cast<const SceneGroup*>(cmd.p0)->submission;
                },sortStats);
                const bool reordered=sort && plan && sortStats.moves!=moves;
                auto command=[&](uint32_t i)->const Cmd& { return source(reordered ? order[i] : i); };
                if (audit) {
                    ++stats.windows;
                    stats.packets+=n;
                    if (n>1) stats.grouped+=n;
                    stats.maximum=std::max(stats.maximum,n);
                }
                geometry.run(n,cull,[&](uint32_t i)->const fo2scene::Submission& {
                    return static_cast<const SceneGroup*>(command(i).p0)->submission;
                },[&](uint32_t i,const fo2scene::PreparedGeometry& prepared) {
                    // A fatal draw failure must not replay an already issued
                    // command from a permuted window during shutdown.
                    consumed=reordered ? n : i+1;
                    exec(command(i),&prepared);
                    if (audit) ++stats.issued;
                });
            } else {
                if (audit && c.op==OpPresent) {
                    std::fprintf(stderr,"[FO2 GEOMETRY WINDOW] windows=%u packets=%u grouped=%u max=%u issued=%u\n",
                                 stats.windows,stats.packets,stats.grouped,stats.maximum,stats.issued);
                    std::fprintf(stderr,"[FO2 OPAQUE ORDER] enabled=%d eligible=%u moves=%u before=%u after=%u pipelines=%u textures=%u constants=%u\n",
                                 int(sort),sortStats.eligible,sortStats.moves,sortStats.before,sortStats.after,
                                 sortStats.pipelines,sortStats.textures,sortStats.constants);
                    stats={};
                }
                if (c.op==OpPresent) sortStats={};
                exec(c);
            }
        } catch(const std::exception& e){
            static bool reported=false;
            if(!reported){reported=true;NFS_RUNTIME_LOG(ANDROID_LOG_ERROR,"NFSU2","Metal rendering failed; stopping guest: %s",e.what());}
            // A failed Present must still release the producer's frame wait.
            if(c.op==OpPresent)finishPresent();
            requestGuestRuntimeStop();
        }
        tail.store(t+consumed,std::memory_order_release);
        if(prof){
            struct Acc{uint64_t ns=0,n=0,slow=0,slowNs=0;};static Acc acc[OpCount][160];static auto last=std::chrono::steady_clock::now();static uint64_t lastPresents=0;
            const auto p1=std::chrono::steady_clock::now();const uint64_t d=std::chrono::duration_cast<std::chrono::nanoseconds>(p1-p0).count();
            Acc& a=acc[pop][pmethod<160?pmethod:159];a.ns+=d;a.n+=consumed;if(d>300000){++a.slow;a.slowNs+=d;}
            if(p1-last>std::chrono::seconds(4)){
                const uint64_t pd=presentsDone.load();const double f=double(pd-lastPresents?pd-lastPresents:1);lastPresents=pd;last=p1;
                std::string line;char b[160];
                for(int k=0;k<8;++k){Acc* best=nullptr;int bo=0,bm=0;for(int o=0;o<OpCount;++o)for(int m=0;m<160;++m)if(acc[o][m].ns&&(!best||acc[o][m].ns>best->ns)){best=&acc[o][m];bo=o;bm=m;}
                    if(!best)break;std::snprintf(b,sizeof b," op%d/m%d %.2fms n=%.0f slow=%.1f(%.2fms);",bo,bm,best->ns/1e6/f,best->n/f,best->slow/f,best->slowNs/1e6/f);line+=b;*best=Acc();}
                for(auto& row:acc)for(auto& x:row)x=Acc();
                std::printf("[FO2 RTPROF] %.0f frames, per frame:%s\n",f,line.c_str());
            }
        }
        // Producers waiting for the queue to drain (sync calls) are woken by the sync command itself;
        // a plain drain() polls with a short timed wait.
    }
}
void start(){
    if(running.load())return;
    enabled=true;nfsSetPaceOnGameThread(true);
    queue=new Cmd[queueSize];running=true;worker=std::thread(loop);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Render thread started");
}
void stop(){
    if(!running.load())return;
    drain();running=false;{std::lock_guard<std::mutex> l(wakeMutex);wakeCv.notify_all();}
    if(worker.joinable())worker.join();
    decodePool.stop();
    delete[] queue;
    queue=nullptr;
    enabled=false;
    for(auto& groups:sceneGroups)groups.clear();
    for(auto& pages:materialPages)pages={};
    for(auto& pages:groupPages)pages={};
    for(auto& pages:singlePages)pages={};
    materialScope={};
    for(auto& pins:uploadPins)pins.clear();
    for(auto& pins:texturePins)pins.clear();
    for(auto& pins:targetPins)pins.clear();
    resetBindings();
}

// Handle -> native lookups for SetTexture/SetStreamSource/... (thousands per frame): a direct-mapped cache on the
// game thread, invalidated whenever a handle is retired (handlesRetiredEpoch). Unknown handles are not cached: an
// object created later at that handle does not bump the epoch. 2048 slots: a race frame binds a few hundred vertex
// buffers, which kept evicting each other in the former 256. Plain statics (not per thread: 48 KB each): D3D9 calls
// come from guest threads holding the machine, one at a time.
constexpr uint32_t handleCacheSlots=2048;
inline uint32_t handleCacheSlot(uint32_t address){return (address*0x9E3779B1u)>>21;}   // top 11 bits
Object* cachedObject(uint32_t address){
    if(!address)return nullptr;
    struct Entry{uint32_t address;uint64_t epoch;Object* object;};
    static Entry cache[handleCacheSlots];
    Entry& e=cache[handleCacheSlot(address)];
    const uint64_t curEpoch=handlesRetiredEpoch.load(std::memory_order_acquire);
    if(e.address==address&&e.epoch==curEpoch)return e.object;
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    auto found=objects.find(address);Object* o=found==objects.end()?nullptr:&found->second;
    if(o)e={address,curEpoch,o};
    return o;
}
// Dynamic buffers retain a guest mirror. Static uploads initially use a temporary.
// Unlock copies the modified range into the frame arena for ordered consumption.
struct BufferShadow {uint32_t guest=0,size=0,offset=0,lockSize=0,flags=0;bool locked=false;bool dynamic=false;bool touched=false;uint32_t temp=0;fo2render::WrittenRange written;};
std::unordered_map<uint32_t,BufferShadow> bufferShadows;
void forgetBufferShadow(uint32_t address){
    auto it=bufferShadows.find(address);if(it==bufferShadows.end())return;
    if(it->second.guest)freeGuest(it->second.guest);if(it->second.temp)freeGuest(it->second.temp);bufferShadows.erase(it);
}
// A breakpoint for gdb: FO2_VB_LOCK_LOG=1 calls it on some locks of the big dynamic vertex buffers.
extern "C" __attribute__((noinline)) void fo2_lock_mark(uint32_t size){(void)size;__asm__("");}
// Read the current revision once when a lock gains a permanent guest mirror.
void readBufferShadow(BackendGeometry* geometry,void* host,uint32_t bytes) {
    runOnRenderThread([&]{
        if (!geometry->read(host,bytes)) throw std::runtime_error("Invalid geometry mirror read");
    });
}
bool lockBufferAsync(uint32_t kind,const uint32_t* args,uint32_t* count,uint32_t* result){
    if((args[4]&D3DLOCK_READONLY)&&(args[4]&D3DLOCK_DISCARD)){
        *count=5;*result=D3DERR_INVALIDCALL;return true;
    }
    Object* o=cachedObject(args[0]);if(!o||static_cast<uint32_t>(o->kind)!=kind)return false;
    if (!o->geometry || o->staging.guest) return false;
    auto it=bufferShadows.find(args[0]);
    if(it==bufferShadows.end()){
        const auto size=o->geometry->size;
        BufferShadow sh;sh.size=size;sh.dynamic=o->geometry->dynamic && size && size<=(4u<<20);
        if(sh.dynamic){
            sh.guest=allocateGuest(size);if(!sh.guest)return false;
            readBufferShadow(o->geometry,pointer(sh.guest),size);
            sh.written.include(0,size);
        }
        it=bufferShadows.emplace(args[0],sh).first;
    }
    BufferShadow& sh=it->second;
    if (sh.locked) { *count=5; *result=D3DERR_INVALIDCALL; return true; }
    // FO2_VB_LOCK_LOG=1: gdb's breakpoint fo2_lock_mark on one lock in 16 of the big dynamic vertex buffers (`bt` names the lifted callers).
    static const bool logLocks=std::getenv("FO2_VB_LOCK_LOG")!=nullptr;
    if(logLocks&&kind==6&&sh.size>=(512u<<10)){static uint32_t calls=0;if(args[2]>96&&(++calls&15)==0)fo2_lock_mark(args[2]);}
    if(!sh.dynamic){
        // Static buffers (world geometry streamed in while driving): the first lock of a new buffer fills
        // it, so it needs no previous contents. Lock hands out a zeroed temporary; Unlock queues the bytes.
        // Later locks (the contents then matter) stay synchronous. ~5 synchronous calls per frame before.
        static const bool off=[]{const char* e=std::getenv("NFSU2_ASYNC_STATIC_BUFFERS");return e&&e[0]=='0';}();
        const uint32_t offset=args[1];uint32_t size=args[2];
        // FlatOut 2 locks some static buffers again every race frame (~1.2 lock/unlock pairs a frame): at its
        // second lock a buffer gets the dynamic buffers' permanent guest copy (read once here), so this one and
        // the next locks no longer wait. FO2_ASYNC_RELOCKS=0: those locks stay synchronous.
        static const bool relocks=[]{const char* e=std::getenv("FO2_ASYNC_RELOCKS");return !(e&&e[0]=='0');}();
        if(!off&&relocks&&sh.touched&&!sh.locked&&!sh.temp&&sh.size&&sh.size<=(4u<<20)&&args[3]){
            sh.guest=allocateGuest(sh.size);
            if(sh.guest){
                readBufferShadow(o->geometry,pointer(sh.guest),sh.size);
                sh.written.include(0,sh.size);
                sh.dynamic=true;
                return lockBufferAsync(kind,args,count,result);
            }
        }
        if(off||sh.touched||sh.locked||!args[3]||(args[4]&D3DLOCK_READONLY)||!sh.size||offset>sh.size)return false;
        if(!size)size=sh.size-offset;
        if(size>sh.size-offset||size>(8u<<20))return false;
        sh.touched=true;
        const uint32_t temp=allocateGuest(size);if(!temp)return false;
        std::memset(pointer(temp),0,size);
        sh.temp=temp;sh.offset=offset;sh.lockSize=size;sh.flags=args[4];sh.locked=true;
        *count=5;write(args[3],temp);*result=D3D_OK;return true;
    }
    *count=5;
    if(sh.locked||!args[3]){*result=D3DERR_INVALIDCALL;return true;}
    uint32_t offset=args[1],size=args[2];
    if(offset>sh.size||(size&&size>sh.size-offset)){*result=D3DERR_INVALIDCALL;return true;}
    if(!size)size=sh.size-offset;
    if (!sh.guest) {
        sh.guest=allocateGuest(sh.size);
        if (!sh.guest) {
            // Ordered staging will own this lock/unlock pair. A subsequent
            // lock must read back the resulting revision.
            bufferShadows.erase(it);
            return false;
        }
        if (sh.touched && !(args[4]&D3DLOCK_DISCARD)) {
            readBufferShadow(o->geometry,pointer(sh.guest),sh.size);
            sh.written.include(0,sh.size);
        } else std::memset(pointer(sh.guest),0,sh.size);
    }
    // DISCARD invalidates the whole vertex/index buffer, not just the lock
    // interval. Otherwise the permanent guest mirror re-uploads stale slots.
    if(args[4]&D3DLOCK_DISCARD) {
        const auto cleared=sh.written.discard(pointer(sh.guest));
        if (auto* s=fo2render::geometryMetrics()) s->guestZero+=cleared;
    }
    sh.written.include(offset,size);
    sh.offset=offset;sh.lockSize=size;sh.flags=args[4];sh.locked=true;
    write(args[3],sh.guest+offset);*result=D3D_OK;return true;
}
void queueBufferUpload(BackendGeometry* geometry,const BufferShadow& sh,const void* source,fo2scene::Snapshot pin={}){
    if (!geometry) throw std::runtime_error("Missing native geometry on unlock");
    Cmd c{};
    c.op=OpBufferUpdate;
    // OpRelease for this wrapper always follows its pending uploads.
    c.obj=geometry;
    c.a[0]=sh.offset;c.a[1]=sh.lockSize;c.detail=(sh.flags&D3DLOCK_DISCARD)!=0;
    if (pin) {
        c.p0=pin->bytes.data();
        uploadPins[arenaIndex].push_back(std::move(pin));
    } else {
        c.p0=copyData(source,sh.lockSize);
        if (auto* s=fo2render::geometryMetrics()) s->arena+=sh.lockSize;
    }
    if (appendGroup(groupContext,fo2render::GroupUpload{geometry,c.p0,sh.offset,sh.lockSize,c.detail!=0})) {
        ++groupStats.uploads;
        return;
    }
    push(c);
}
bool unlockBufferAsync(uint32_t kind,const uint32_t* args,uint32_t* count,uint32_t* result){
    auto it=bufferShadows.find(args[0]);if(it==bufferShadows.end())return false;
    BufferShadow& sh=it->second;
    if(!sh.dynamic){
        if(!sh.temp||!sh.locked)return false;
        *count=1;sh.locked=false;*result=D3D_OK;
        Object* o=cachedObject(args[0]);
        if(o) {
            auto* src=pointer(sh.temp);
            auto pin=trackGeometry(args[0],o->geometry,sh.offset,src,sh.lockSize,sh.flags&D3DLOCK_DISCARD);
            queueBufferUpload(o->geometry,sh,src,std::move(pin));
        }
        freeGuest(sh.temp);sh.temp=0;return true;
    }
    *count=1;
    if(!sh.locked){*result=D3DERR_INVALIDCALL;return true;}
    sh.locked=false;*result=D3D_OK;
    if((sh.flags&D3DLOCK_READONLY)||(!sh.lockSize && !(sh.flags&D3DLOCK_DISCARD)))return true;
    Object* o=cachedObject(args[0]);if(!o)return true;
    if (fo2scene::tracking()) fo2scene::resources.upload(args[0],kind==7,sh.size,sh.offset,
        pointer(sh.guest+sh.offset),sh.lockSize,sh.flags&D3DLOCK_DISCARD,true);
    queueBufferUpload(o->geometry,sh,pointer(sh.guest+sh.offset));return true;
}
// A fresh or discarded level can be filled without reading prior pixels.
std::unique_ptr<DecodeJob> prepareDecode(const Cmd& c,fo2render::PixelTarget target,
                                         std::shared_ptr<CompressedTexture> compressed,bool threaded){
    const auto level=c.a[0];
    target.level=level;
    const auto bytes=compressed->bytes(0,level).size();
    if(bytes!=c.a[1])throw std::runtime_error("Incomplete DXT level upload");
    return std::unique_ptr<DecodeJob>(new DecodeJob{compressed->mode(),compressed->mipWidth(level),compressed->mipHeight(level),
                            static_cast<const uint8_t*>(c.p0),bytes,{},std::move(target),false,false,
                            std::move(compressed),threaded,{}});
}
// Flush earlier work while the producer still owns the payload. Launch a
// decoder only when no fallible packet construction remains before publication.
template<class T> void pushUpload(Cmd c,std::unique_ptr<T> payload,uint32_t pinnedGuest=0) {
    groupBarrier();
    const auto rayOnly=uint8_t(fo2OffcameraRayOnlyDraw());
    // Reserve the retirement record after any arena rollover, before a
    // worker borrows guest bytes. Publication cannot allocate another slot.
    if (pinnedGuest) pendingMips.push_back({head.load(std::memory_order_relaxed)+1,pinnedGuest,c.a[1]});
    if constexpr (std::is_same_v<T,DecodeJob>) {
        if (payload->submitted) {
            try { decodePool.submit(payload.get()); }
            catch (...) {
                if (pinnedGuest) pendingMips.pop_back();
                throw;
            }
        }
        c.obj2=payload.release();
    } else {
        c.obj=payload.release();
    }
    publish(c,false,rayOnly);
}
// firstRow stores row + 1. Zero selects a complete level upload.
struct TexLock {uint32_t guest=0,size=0,pitch=0,rows=0,rowBytes=0,firstRow=0,leftBytes=0;};
std::unordered_map<uint64_t,TexLock> texLocks;
std::unordered_set<uint64_t> texTouched;  // texture levels locked at least once: their contents matter
void forgetTextureLocks(uint32_t address){
    for(uint32_t level=0;level<16;++level){
        const uint64_t key=(uint64_t(address)<<32)|level;texTouched.erase(key);
        auto it=texLocks.find(key);if(it!=texLocks.end()){freeGuest(it->second.guest);texLocks.erase(it);}
    }
}
bool beginMipWrite(uint32_t handle,uint32_t level,uint32_t out,uint32_t rect,uint32_t flags) {
    static const bool off=[]{const char* e=std::getenv("NFSU2_ASYNC_TEX");return e&&e[0]=='0';}();
    const auto key=lockKey(handle,level);
    Object* o=cachedObject(handle);if(!o||o->kind!=Kind::Texture||!o->pixels.storage||!out||level>=16)return false;
    const bool fresh=texTouched.insert(key).second;
    if(off || (rect && (flags&D3DLOCK_DISCARD)) || (flags&D3DLOCK_READONLY) || texLocks.count(key))return false;
    const bool preserve=rect || (!fresh && !(flags&D3DLOCK_DISCARD));
    // Repeated plain writes need the previous pixels. Keep aliased views
    // and compressed shadows on their ordered mapping path.
    if (preserve && (o->children || o->compressed.texture)) return false;
    TexLock L;CompressedTexture* ct=o->compressed.texture.get();
    if(ct){if(level>=ct->levels||ct->faces!=1)return false;L.pitch=ct->pitch(level);L.rows=(ct->mipHeight(level)+3)/4;L.rowBytes=L.pitch;}
    else{
        D3DSURFACE_DESC d{};if(FAILED(backendDescribe({o->pixels.storage,0,level},&d)))return false;
        if(d.Pool==D3DPOOL_DEFAULT||(d.Usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL)))return false;
        try{L.rowBytes=rowBytes(d.Format,d.Width);}catch(...){return false;}
        L.rows=blockCompressed(d.Format)?(d.Height+3)/4:d.Height;L.pitch=(L.rowBytes+3)&~3u;
        if (preserve && L.pitch!=L.rowBytes) return false;
        if (rect) {
            const auto& r=*static_cast<const RECT*>(pointer(rect));
            if (blockCompressed(d.Format) || r.left<0 || r.right<=r.left || uint32_t(r.right)>d.Width ||
                r.top<0 || r.bottom<=r.top || uint32_t(r.bottom)>d.Height) return false;
            const auto unit=L.rowBytes/d.Width;
            L.leftBytes=uint32_t(r.left)*unit;
            L.rowBytes=uint32_t(r.right-r.left)*unit;
            L.firstRow=uint32_t(r.top)+1;
            L.rows=uint32_t(r.bottom-r.top);
        }
    }
    const uint64_t bytes=uint64_t(L.pitch)*L.rows;
    if(!bytes||bytes>(8u<<20))return false;
    L.size=uint32_t(bytes);
    reclaimMips();
    L.guest=allocateGuest(L.size);
    if (!L.guest) return false;
    if (preserve) {
        const fo2render::PixelTarget target{o->pixels.storage,0,level};
        bool ok=false;
        runOnRenderThread([&]{
            ok=L.firstRow ? target.storage->readRows(0,level,{L.firstRow-1,L.leftBytes,L.rowBytes,L.rows},
                                                     pointer(L.guest),L.size,L.pitch)
                          : target.read(pointer(L.guest),L.size,L.pitch);
        });
        if (!ok) {freeGuest(L.guest);return false;}
        ++resourceStats.mipReads;
    } else std::memset(pointer(L.guest),0,L.size);
    texLocks[key]=L;write(out,L.pitch);write(out+4,L.guest);return true;
}
bool endMipWrite(uint32_t handle,uint32_t level) {
    auto it=texLocks.find(lockKey(handle,level));
    if(it==texLocks.end())return false;
    const auto L=it->second;
    texLocks.erase(it);
    struct GuestSpan {
        uint32_t address;
        ~GuestSpan(){if(address)freeGuest(address);}
    } span{L.guest};
    auto* o=cachedObject(handle);
    if(o && o->kind==Kind::Texture){
        Cmd c{};c.op=OpTexUpload;
        c.a[0]=level;c.a[1]=L.size;c.a[2]=L.pitch;c.a[3]=L.rows;c.a[4]=L.rowBytes;c.a[5]=L.firstRow;c.a[6]=L.leftBytes;
        reclaimMips();
        // Keep the guest heap bounded even if the consumer stalls.
        const bool pin=L.size<=(8u<<20)-pendingMipBytes;
        c.p0=pin ? pointer(L.guest) : copyData(pointer(L.guest),L.size);
        const auto pinnedGuest=pin ? L.guest : 0;
        if(o->compressed.texture) pushUpload(c,prepareDecode(c,o->pixels,o->compressed.texture,decodePool.enabled()),pinnedGuest);
        else pushUpload(c,std::make_unique<fo2render::PixelTarget>(fo2render::PixelTarget{o->pixels.storage,0,level}),pinnedGuest);
        if (pin) {
            span.address=0;
            pendingMipBytes+=L.size;
            ++resourceStats.pinnedMips;
            resourceStats.pinnedBytes+=L.size;
            return true;
        }
        ++resourceStats.copiedMips;
    }
    return true;
}
bool textureLockAsync(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    if (method==19) {
        if (!beginMipWrite(args[0],args[1],args[2],args[3],args[4])) return false;
        *count=5;
    } else {
        if (!endMipWrite(args[0],args[1])) return false;
        *count=2;
    }
    *result=D3D_OK;
    return true;
}
// ---- Surface locks without waiting (Alien Shooter 2: its HUD text textures, ~20-45 lock/unlock pairs a frame) ----
// A plain texture level (not a render target, not DXT) gets a guest copy of its pixels, read once through the
// render thread. Its locks hand out that copy at once; an unlock that may have written queues the whole surface
// for upload. The copies are dropped by what can change pixels behind them: the device's copy calls
// (UpdateSurface ... ColorFill), Reset, and a lock of the owning texture. A copy belongs to one native surface:
// a handle reused by another object is caught there (the campaign creates and frees textures by the thousand,
// so a global epoch would refill every copy every frame). FO2_ASYNC_SURFACE_LOCKS=0: the synchronous path.
struct SurfaceShadow {uint32_t guest=0,pitch=0,rows=0,rowBytes=0,bpp=0,flags=0,parent=0;uint64_t serial=0;const void* native=nullptr;bool locked=false,stale=false;fo2render::PixelTarget pixels;};
std::unordered_map<uint32_t,SurfaceShadow> surfaceShadows;
// Both allocators can reuse their addresses; object serial distinguishes lifetimes.
bool surfaceShadowMatches(const SurfaceShadow& shadow,const Object* object){
    return object&&object->kind==Kind::Surface&&shadow.native==object->identity()&&shadow.serial==object->serial;
}
// Called after guest threads have joined. Even a locked shadow is now
// abandoned and its guest allocation must not survive the guest heap.
void releaseSurfaceShadows(){
    for(auto& entry:surfaceShadows)freeGuest(entry.second.guest);
    surfaceShadows.clear();
}
void dropSurfaceShadows(uint32_t parent=0){   // 0: all of them
    for(auto it=surfaceShadows.begin();it!=surfaceShadows.end();){
        if(parent&&it->second.parent!=parent){++it;continue;}
        if(it->second.locked){it->second.stale=true;++it;continue;}
        freeGuest(it->second.guest);it=surfaceShadows.erase(it);
    }
}
// The copies of surfaces released since (their handle gone or reused): their guest memory back.
void sweepSurfaceShadows(){
    for(auto it=surfaceShadows.begin();it!=surfaceShadows.end();){
        Object* o=cachedObject(it->first);
        if(!surfaceShadowMatches(it->second,o)){freeGuest(it->second.guest);it=surfaceShadows.erase(it);}
        else ++it;
    }
}
// Only guest-owned shadows may bypass the worker. Plain surfaces and other
// native mappings must finish in FIFO order with reads and transfers, even
// for CPU-only pixels. The object table mutex does not protect pixel access.
bool surfaceLockAsync(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    static const bool on=[]{const char* e=std::getenv("FO2_ASYNC_SURFACE_LOCKS");return !(e&&e[0]=='0');}();
    if(!on)return false;
    Object* self=cachedObject(args[0]);
    auto found=surfaceShadows.find(args[0]);
    // the handle now names another object: the copy is not its pixels
    if(found!=surfaceShadows.end()&&!surfaceShadowMatches(found->second,self)){
        freeGuest(found->second.guest);surfaceShadows.erase(found);found=surfaceShadows.end();
    }
    if(method==14){  // UnlockRect
        if(found==surfaceShadows.end()||!found->second.locked)return false;
        SurfaceShadow& s=found->second;s.locked=false;
        if(!(s.flags&D3DLOCK_READONLY)&&s.native){
            Cmd c{};c.op=OpSurfaceUpload;
            c.a[1]=s.pitch*s.rows;c.a[2]=s.pitch;c.a[3]=s.rows;c.a[4]=s.rowBytes;
            c.p0=copyData(pointer(s.guest),c.a[1]);
            pushUpload(c,std::make_unique<fo2render::PixelTarget>(s.pixels));
        }
        if(s.stale){freeGuest(s.guest);surfaceShadows.erase(found);}
        *count=1;*result=D3D_OK;return true;
    }
    // LockRect(surface, out D3DLOCKED_RECT, rect, flags)
    const uint32_t out=args[1],rect=args[2],flags=args[3];
    if(!out)return false;
    if(found==surfaceShadows.end()){
        Object* o=self;if(!o||o->kind!=Kind::Surface||!o->parent||o->compressed.texture)return false;
        Object* parent=cachedObject(o->parent);if(!parent||parent->compressed.texture)return false;
        D3DSURFACE_DESC d{};if(FAILED(backendDescribe(o->pixels,&d))||d.Usage||blockCompressed(d.Format))return false;
        SurfaceShadow s;
        try{s.rowBytes=rowBytes(d.Format,d.Width);}catch(...){return false;}
        s.bpp=s.rowBytes/d.Width;s.pitch=(s.rowBytes+3)&~3u;s.rows=d.Height;
        const size_t bytes=size_t(s.pitch)*s.rows;if(!bytes||bytes>(256u<<10))return false;
        s.guest=allocateGuest(uint32_t(bytes));if(!s.guest)return false;
        uint8_t* dst=static_cast<uint8_t*>(pointer(s.guest));bool ok=false;
        s.pixels=o->pixels;
        runOnRenderThread([&]{ok=s.pixels.read(dst,bytes,s.pitch);});
        if(!ok){freeGuest(s.guest);return false;}
        s.native=o->identity();s.parent=o->parent;s.serial=o->serial;found=surfaceShadows.emplace(args[0],s).first;
    }
    SurfaceShadow& s=found->second;if(s.locked)return false;
    uint32_t offset=0;
    if(rect){const RECT* r=static_cast<const RECT*>(pointer(rect));offset=uint32_t(r->top)*s.pitch+uint32_t(r->left)*s.bpp;}
    s.locked=true;s.flags=flags;
    write(out,s.pitch);write(out+4,s.guest+offset);*count=4;*result=D3D_OK;return true;
}
// Guest thread: queue a deferrable call, or return false (the caller then runs it synchronously).
// ---- Vertex/index buffers created and released without waiting for the render thread ----
// Creating the CPU-side buffer object on the guest thread avoids draining the queue.
// The backend defers GPU allocation to first use. A final Release retires the guest wrapper
// and queues native destruction behind pending users. NFSU2_ASYNC_BUFFERS=0 uses synchronous calls.
uint64_t statAsyncCreates=0,statAsyncReleases=0;
static bool asyncBuffersOn(){static const bool on=[]{const char* e=std::getenv("NFSU2_ASYNC_BUFFERS");return !(e&&e[0]=='0');}();return on;}
bool createBufferAsync(GraphicsObject* deviceObject,uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    if(!asyncBuffersOn()||!args[5]||args[6]||!args[1]||args[1]>(16u<<20))return false;
    (void)deviceObject;
    const auto handle=createGeometryHandle(method==27,args[1],args[2],args[3]);
    if (!handle) return false;
    write(args[5],handle);
    // Only a guest Lock needs a mirror. A fresh stream is known to be zero.
    if ((args[2]&D3DUSAGE_DYNAMIC) && args[1]<=(4u<<20)) {
        auto& sh=bufferShadows[handle];
        sh.size=args[1];
        sh.dynamic=true;
    }
    *count=7;*result=D3D_OK;++statAsyncCreates;return true;
}
// ---- Textures created without waiting for the render thread ----
// Create the CPU-side texture object without draining the render queue. Render targets and depth
// textures use synchronous creation. NFSU2_ASYNC_TEXTURES=0 disables deferred creation.
uint64_t statAsyncTextureCreates=0;
// The named loader brackets one CreateTexture with open/finish on the guest thread.
thread_local bool pendingBlockChain=false;
static bool asyncTexturesOn(){static const bool on=[]{const char* e=std::getenv("NFSU2_ASYNC_TEXTURES");return !(e&&e[0]=='0');}();return on;}
bool createTextureAsync(GraphicsObject* deviceObject,const uint32_t* args,uint32_t* count,uint32_t* result){
    // CreateTexture(device, width, height, levels, usage, format, pool, out texture, shared handle)
    const uint32_t width=args[1],height=args[2],levels=args[3],usage=args[4],outTexture=args[7],sharedHandle=args[8];
    const auto requestedFormat=static_cast<D3DFORMAT>(args[5]);const auto pool=static_cast<D3DPOOL>(args[6]);
    if(!asyncTexturesOn()||sharedHandle||!outTexture||!width||!height||(usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL)))return false;
    // This path decodes DXT uploads on the CPU and uses an RGBA texture.
    const D3DFORMAT nativeFormat=compressedFormat(requestedFormat)?D3DFMT_A8B8G8R8:requestedFormat;
    auto device=static_cast<DeviceHandle*>(deviceObject);
    static const bool eager=std::getenv("FO2_EAGER_TEXTURES")!=nullptr;
    const auto init=eager || nativeFormat==requestedFormat ? TextureInit::Full :
                    pendingBlockChain ? TextureInit::BlockChain : TextureInit::DecodedDXT;
    auto texture=backendAllocateTexture(device,width,height,levels,1,usage,nativeFormat,pool,init);
    const uint32_t handle=publishTexture(texture);
    if (!handle) return false;
    if(nativeFormat!=requestedFormat){
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        setCompressedTexture(objects.at(handle),std::make_shared<CompressedTexture>(requestedFormat,width,height,backendImage(texture.get())->levels,1));
    }
    write(outTexture,handle);*count=9;*result=D3D_OK;++statAsyncTextureCreates;return true;
}
// The game's device (one): its guest handle and native object, valid while handlesRetiredEpoch is unchanged.
// Preserve the lifted ECX/EDX value without looking up a guest method per mesh.
uint32_t deviceDescriptor=0;
uint64_t deviceSerial=0;
fo2render::CommandContext* commandContext=nullptr;
uint32_t deviceHandle=0;GraphicsObject* deviceNative=nullptr;uint64_t deviceHandleEpoch=~0ull;
// ---- Render target and depth surface queries without waiting (FlatOut 2) ----
// A known null attachment differs from a binding we have not queried.
// Keep the storage, never an extra guest reference. Recreate a wrapper
// only if the lifted game explicitly asks for one.
static bool asyncTargetsOn(){static const bool on=[]{const char* e=std::getenv("FO2_ASYNC_TARGETS");return !(e&&e[0]=='0');}();return on;}
void noteSurfaceQuery(uint32_t method,const uint32_t* args) {
    const bool depth=method==40;
    const auto out=args[depth ? 1 : 2];
    if (!out || (!depth && args[1])) return;
    uint32_t h=0;
    std::memcpy(&h,pointer(out),4);
    auto* entry=cachedObject(h);
    if (h && (!entry || !entry->surface)) return;
    (depth ? depthBinding : colorBinding)={backendRetain(entry ? entry->surface : nullptr),true};
}
// FO2_SPARKS=0: FlatOut 2's particle strips (sparks, dust: 24-byte vertices, triangle strips from a big dynamic
// buffer) are not drawn at all (otherwise the Metal adapter repairs incomplete strips).
// The HUD is drawn the same way from the same buffer but flat on the
// screen (c3, the clip w row, is 0,0,0,1): only perspective draws count, and with c3 unknown here (the
// constant shadow is forgotten at synchronous calls) the draw is left alone.
bool particleStrip(uint32_t type,uint32_t vertices){
    if(!shadow || !shadow->vscValid[3] || type!=D3DPT_TRIANGLESTRIP || vertices<4) return false;
    const auto& stream=shadow->buffers.streams[0];
    if (stream.stride!=24 || !stream.storage) return false;
    const float* w=shadow->vsc[3];
    if(std::fabs(w[0])+std::fabs(w[1])+std::fabs(w[2])<1e-6f)return false;
    return stream.storage->dynamic && stream.storage->size>=(512u<<10) && stream.storage->size<=(4u<<20);
}
// Only the guest boundary depends on these binary layouts.
static_assert(sizeof(D3DVIEWPORT9)==sizeof(fo2render::Viewport));
static_assert(sizeof(RECT)==sizeof(fo2render::Scissor) && sizeof(D3DRECT)==sizeof(fo2render::Scissor));
static_assert(sizeof(D3DMATRIX)==sizeof(fo2render::TransformMatrix));
static_assert(sizeof(D3DMATERIAL9)==sizeof(fo2render::SurfaceMaterial));
static_assert(sizeof(WINBOOL)==sizeof(int32_t));
inline bool publishState(const fo2render::StateUpdate& u,fo2render::CommandContext* device) {
    if (pendingPass.pass && pendingPass.context==device && !recordingBlock &&
        pendingPass.rayOnly==fo2OffcameraRayOnlyDraw() && pendingPass.pass->append(u)) {
        return true;
    }
    if (appendGroup(device,u)) return true;
    Cmd c{};c.op=OpStateUpdate;c.context=device;
    c.store(u);
    push(c);
    return true;
}

inline void rememberColorTarget(std::shared_ptr<BackendSurface> storage) {
    auto* surface=storage.get();
    colorBinding={std::move(storage),true};
    viewportKnown=surface!=nullptr;
    if (surface)
        viewportShadow={0,0,surface->view->width,surface->view->height,0.f,1.f};
}

// The game only borrows this view long enough to set color slot zero.
// Pin it like a restored attachment, without allocating a guest handle.
bool bindMipTarget(uint32_t texture,bool cube,unsigned face,unsigned level) {
    auto* entry=cachedObject(texture);
    if (!entry || entry->kind!=(cube ? Kind::Cube : Kind::Texture)) return false;
    auto view=backendMip(entry->texture,face,level);
    if (!view) return false;
    targetPins[arenaIndex].push_back({view,{}});
    rememberColorTarget(std::move(view));
    publishState({fo2render::StateField::ColorTarget,0,0,0,colorBinding.storage.get()},commandContext);
    ++surfaceStats.mipTargets;
    if (cube) ++surfaceStats.cubeTargets;
    return true;
}

fo2render::RasterPassRef captureMeshPass() {
    // Seal any embedded uploads before sampling the publication sequence.
    if (groupContext) groupBarrier();
    if (!colorBinding.known || !depthBinding.known || !viewportKnown ||
        !scissorKnown || !scissorEnabledKnown) {
        auto* device=static_cast<DeviceHandle*>(deviceNative);
        SavedTargets targets;
        fo2render::RasterPass initial;
        submitFunction([&]{
            initial=backendRasterPass(commandContext);
            targets={backendAttachment(device,false),backendAttachment(device,true)};
        },false);
        if (!colorBinding.known) colorBinding={std::move(targets.color),true};
        if (!depthBinding.known) depthBinding={std::move(targets.depth),true};
        if (!viewportKnown) std::memcpy(&viewportShadow,&initial.viewport,sizeof viewportShadow);
        if (!scissorKnown) scissorShadow=initial.scissor;
        if (!scissorEnabledKnown) scissorEnabled=initial.scissorOn;
        viewportKnown=scissorKnown=scissorEnabledKnown=true;
        if (auditPasses) ++meshQueries;
    }
    fo2render::RasterPass pass;
    if (colorBinding.storage) pass.color=colorBinding.storage->view;
    if (depthBinding.storage) pass.depth=depthBinding.storage->view;
    std::memcpy(&pass.viewport,&viewportShadow,sizeof viewportShadow);
    pass.scissor=scissorShadow;
    pass.scissorOn=scissorEnabled;
    return meshPasses.capture(pass,uploadSequence);
}

bool saveTargets() {
    if (!colorBinding.known || !depthBinding.known) {
        // Startup and reset have no producer mirror yet. Read both bindings
        // after earlier FIFO commands without publishing guest surfaces.
        auto* device=static_cast<DeviceHandle*>(deviceNative);
        if (!device) return false;
        SavedTargets initial;
        submitFunction([&]{
            initial.color=backendAttachment(device,false);
            initial.depth=backendAttachment(device,true);
        },false);
        colorBinding={std::move(initial.color),true};
        depthBinding={std::move(initial.depth),true};
    }
    if (!colorBinding.storage) return false;
    savedTargets={colorBinding.storage,depthBinding.storage};
    return true;
}

// 0 selects the original path, 1 restores color only, 2 also enables depth.
int restoreTargets() {
    if (!savedTargets.color) return 0;
    using F=fo2render::StateField;
    targetPins[arenaIndex].push_back(std::move(savedTargets));
    const auto& pair=targetPins[arenaIndex].back();
    rememberColorTarget(pair.color);
    depthBinding={pair.depth,true};
    publishState({F::ColorTarget,0,0,0,pair.color.get()},commandContext);
    publishState({F::DepthTarget,0,0,0,pair.depth.get()},commandContext);
    ++surfaceStats.targetPairs;
    return pair.depth ? 2 : 1;
}

// Native producers already own a contiguous set of float4 rows. Keep
// their shadow, ordering and queue storage identical to guest setters.
inline bool queueParameters(bool vertex,uint32_t first,uint32_t rows,const void* source,
                            fo2render::CommandContext* device) {
    if (!source) return false;
    const uint32_t limit=vertex ? 256u : 32u;
    const size_t bytes=size_t(rows)*16;
    if (!recordingBlock && rows && first<limit && rows<=limit-first) {
        auto regs=vertex ? shadow->vsc : shadow->psc;
        auto valid=vertex ? shadow->vscValid : shadow->pscValid;
        bool same=true;
        for (uint32_t i=0;i<rows && same;++i) same=valid[first+i];
        if (same && !std::memcmp(regs[first],source,bytes)) {
            ++filtered;
            return true;
        }
        std::memcpy(regs[first],source,bytes);
        std::fill_n(valid+first,rows,true);
    }
    using F=fo2render::StateField;
    fo2render::StateUpdate update{vertex ? F::VertexFloat : F::PixelFloat};
    update.slot=first;
    update.value=rows;
    // Reserve before copying. If copying rolls the arena over, publishState
    // emits a standalone update without invalidating the new payload.
    prepareMaterialWrites(device);
    update.data=copyData(source,bytes);
    ++stateStats.constants;
    return publishState(update,device);
}

// Shared by the packed material writer and the remaining guest setters.
inline bool redundantBinding(const fo2render::StateUpdate& u) {
    using F=fo2render::StateField;
    auto& sh=*shadow;
    switch (u.field) {
    case F::Texture:
        return u.slot<sh.textures.size() && sh.textures[u.slot].redundant(static_cast<BackendTexture*>(u.resource));
    case F::VertexProgram: return sh.vs.redundant(static_cast<BackendPipelineResource*>(u.resource));
    case F::PixelProgram: return sh.ps.redundant(static_cast<BackendPipelineResource*>(u.resource));
    case F::Declaration:
        sh.fvfValid=false;
        return sh.decl.redundant(static_cast<BackendPipelineResource*>(u.resource));
    case F::VertexFormat:
        if (sh.fvfValid && sh.fvf==u.value) return true;
        sh.fvf=u.value;
        sh.fvfValid=true;
        sh.decl={};
        return false;
    case F::Raster:
        if (u.key<256) {
            if (sh.rsValid[u.key] && sh.rs[u.key]==u.value) return true;
            sh.rs[u.key]=u.value;
            sh.rsValid[u.key]=true;
        }
        return false;
    case F::Sampler:
        if (u.slot<16 && u.key<16) {
            auto& valid=sh.ssValid[u.slot][u.key];
            auto& previous=sh.ss[u.slot][u.key];
            if (valid && previous==u.value) return true;
            previous=u.value;
            valid=true;
        }
        return false;
    default: return false;
    }
}

inline bool resolveBinding(fo2render::StateUpdate& u,uint32_t handle) {
    using F=fo2render::StateField;
    if (handle) {
        auto* object=cachedObject(handle);
        if (!object) return false;
        if (u.field==F::Texture) {
            if (!object->texture) return false;
            u.resource=object->texture;
        } else {
            if (!object->pipeline || object->pipeline->field!=u.field) return false;
            u.resource=object->pipeline;
        }
    }
    return true;
}

inline bool submitBinding(fo2render::StateUpdate u,uint32_t handle,
                          fo2render::CommandContext* device,bool queued) {
    using F=fo2render::StateField;
    if (!resolveBinding(u,handle)) return false;
    if (queued && !recordingBlock && materialScope.accepts(u)) {
        materialScope.write(u,backendRetain(static_cast<BackendTexture*>(u.resource)));
        return true;
    }
    if (!queued) {
        backendApplyState(device,u);
        return true;
    }
    if (!recordingBlock && redundantBinding(u)) { ++filtered;return true; }
    if (u.field==F::Texture) ++stateStats.texture;
    else if (u.field==F::Sampler || u.field==F::Raster || u.field==F::Declaration) ++stateStats.pipeline;
    else ++stateStats.program;
    if (u.field!=F::Declaration) prepareMaterialWrites(device);
    return publishState(u,device);
}

inline Object* geometryBinding(bool index,uint32_t handle) {
    auto* entry=cachedObject(handle);
    return entry && entry->geometry && entry->kind==(index ? Kind::IndexBuffer : Kind::VertexBuffer)
        ? entry : nullptr;
}

inline bool submitGeometry(bool index,uint32_t slot,uint32_t handle,uint32_t offset,uint32_t stride,
                           fo2render::CommandContext* device,bool direct) {
    auto& bindings=shadow->buffers;
    if (slot>=bindings.streams.size()) return false;
    auto* entry=geometryBinding(index,handle);
    if (handle && !entry) return false;
    auto storage=entry ? std::static_pointer_cast<BackendGeometry>(entry->owner) : nullptr;
    if (!recordingBlock && (index ? bindings.redundantIndices(storage)
                                 : bindings.redundantStream(slot,storage,offset,stride))) {
        ++filtered;
        if (direct) ++bindingStats.elided;
        return true;
    }
    if (direct) ++(index ? bindingStats.indices : bindingStats.vertices);
    else ++stateStats.pipeline;
    using F=fo2render::StateField;
    return publishState({index ? F::Indices : F::Stream,slot,offset,stride,storage.get()},device);
}

inline bool queueState(fo2guest::StateMethod spec,uint32_t method,const uint32_t* args,
                       uint32_t* count,fo2render::CommandContext* device) {
    using F=fo2render::StateField;
    *count=spec.words;
    if (materialProbe.device) materialProbe.observe(method,args);
    if (registerProbe.device) {
        ++registerProbe.calls;
        const auto& bank=registerProbe.bank;
        registerProbe.matched=method==94 && spec.words==4 && args[0]==registerProbe.device &&
            args[1]==bank.first && args[2]==bank.address && args[3]==bank.count &&
            !std::memcmp(pointer(args[2]),bank.data.data(),bank.count*16);
    }
    if (spec.field==F::VertexFloat || spec.field==F::PixelFloat)
        return args[2] && queueParameters(spec.field==F::VertexFloat,args[1],args[3],pointer(args[2]),device);
    if (spec.field==F::Texture) return submitBinding({F::Texture,args[1]},args[2],device,true);
    if (spec.field==F::Sampler) return submitBinding({F::Sampler,args[1],args[2],args[3]},0,device,true);
    if (spec.field==F::VertexProgram || spec.field==F::PixelProgram)
        return submitBinding({spec.field},args[1],device,true);
    BackendPipelineResource* pipeline=nullptr;
    if (spec.field==F::Declaration && args[1]) {
        auto* object=cachedObject(args[1]);
        if (!object || !object->pipeline || object->pipeline->field!=spec.field) return false;
        pipeline=object->pipeline;
    }
    BackendSurface* surface=nullptr;
    if (spec.field==F::ColorTarget || spec.field==F::DepthTarget) {
        const auto handle=args[spec.field==F::ColorTarget ? 2 : 1];
        if (handle) {
            auto* object=cachedObject(handle);
            if (!object || !object->surface) return false;
            surface=object->surface;
        }
    }
    if (spec.field==F::Stream) return submitGeometry(false,args[1],args[2],args[3],args[4],device,false);
    if (spec.field==F::Indices) return submitGeometry(true,0,args[1],0,0,device,false);
    fo2render::StateUpdate u{spec.field};
    switch (spec.field) {
    case F::Texture: case F::Sampler: case F::VertexProgram: case F::PixelProgram:
    case F::VertexFloat: case F::PixelFloat: return false; // dispatched above
    case F::VertexInt: case F::VertexBool:
    case F::PixelInt: case F::PixelBool: {
        const bool scalar=spec.field==F::VertexBool || spec.field==F::PixelBool;
        if (!args[2]) return false;
        u.slot=args[1];u.value=args[3];
        u.data=copyData(pointer(args[2]),size_t(u.value)*(scalar ? 4 : 16));
        ++stateStats.constants;break;
    }
    case F::ColorTarget:
        u.slot=args[1];u.resource=surface;
        if (!u.slot) {
            rememberColorTarget(backendRetain(surface));
        }
        break;
    case F::DepthTarget:
        u.resource=surface;
        depthBinding={backendRetain(surface),true};break;
    case F::Viewport:
        if (!args[1]) return false;
        u.data=copyData(pointer(args[1]),sizeof(fo2render::Viewport));
        if (recordingBlock) {
            recorded.has=recorded.known=true;
            std::memcpy(&recorded.value,u.data,sizeof recorded.value);
        } else {
            std::memcpy(&viewportShadow,u.data,sizeof viewportShadow);viewportKnown=true;
        }
        break;
    case F::Scissor: case F::Material:
        if (!args[1]) return false;
        u.data=copyData(pointer(args[1]),spec.field==F::Scissor ? sizeof(fo2render::Scissor) : sizeof(fo2render::SurfaceMaterial));
        if (spec.field==F::Scissor && !recordingBlock) {
            std::memcpy(&scissorShadow,u.data,sizeof scissorShadow);
            scissorKnown=true;
        }
        break;
    case F::Transform: case F::MultiplyTransform:
        if (!args[2]) return false;
        u.key=args[1];u.data=copyData(pointer(args[2]),sizeof(fo2render::TransformMatrix));break;
    case F::Declaration: u.resource=pipeline;break;
    case F::VertexFormat: u.value=args[1];break;
    case F::Raster:
        u.key=args[1];u.value=args[2];
        if (u.key==D3DRS_SCISSORTESTENABLE && !recordingBlock) {
            scissorEnabled=u.value!=0;
            scissorEnabledKnown=true;
        }
        break;
    case F::TextureStage: u.slot=args[1];u.key=args[2];u.value=args[3];break;
    case F::StreamRate: u.slot=args[1];u.value=args[2];break;
    case F::Stream: case F::Indices:
    case F::None: return false;
    }
    if (!recordingBlock && redundantBinding(u)) { ++filtered;return true; }
    if (spec.field==F::Raster) prepareMaterialWrites(device);
    if (!(spec.field>=F::VertexFloat && spec.field<=F::PixelBool)) ++stateStats.pipeline;
    return publishState(u,device);
}
// Translate the guest ABI before submitting. Calls requiring synchronous
// results stay on the guest compatibility path.
struct FrameStats {
    unsigned presented=0,clear=0,surfaceRefs=0,retired=0;
    unsigned oldPresent=0,oldClear=0,oldSurfaceRefs=0;
};
FrameStats frameStats;

bool queueClear(fo2render::CommandContext* device,const fo2render::ClearRegion& region,uint32_t rects,bool direct) {
    if (region.count && !rects) return false;
    Cmd c{};c.context=device;c.op=OpClear;c.store(region);
    if (region.count) c.p0=copyData(pointer(rects),size_t(region.count)*sizeof(fo2render::Scissor));
    ++(direct ? frameStats.clear : frameStats.oldClear);
    push(c);
    return true;
}

inline bool queueDeviceCall(uint32_t method,const uint32_t* args,uint32_t* count,fo2render::CommandContext* device) {
    const auto spec=fo2guest::stateMethod(method);
    if (spec.words) return queueState(spec,method,args,count,device);
    if (method==3 && deviceResetPending) return false;
    if (method==3 || method==41 || method==42) { *count=1;return true; }
    if (method==77) { *count=2;return true; } // Software vertex processing is always disabled.
    if (method==51 || method==53 || method==55) {
        // Fixed-function lights and user clip planes are absent from this pipeline.
        static bool logged[3]{};
        auto& seen=logged[(method-51)/2];
        if (!seen) {
            seen=true;
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"FO2","Ignored fixed-function state slot=%u",method);
        }
        ++stateStats.legacy;*count=3;return true;
    }
    if (method!=43 && (method<81 || method>84)) return false;
    Cmd c{};c.context=device;
    if (method==43) {
        *count=7;
        fo2render::ClearRegion region{args[1],args[3],args[4],0,args[6]};
        std::memcpy(&region.depth,&args[5],sizeof region.depth);
        return queueClear(device,region,args[2],false);
    } else {
        const bool indexed=method==82 || method==84,immediate=method>=83;
        *count=immediate ? (indexed ? 9 : 5) : (indexed ? 7 : 4);
        const auto start=immediate ? 0u : args[indexed ? 5 : 2];
        const auto n=args[immediate ? (indexed ? 4 : 2) : (indexed ? 6 : 3)];
        fo2render::DrawRange range;
        if (!fo2guest::drawRange(args[1],start,n,indexed && !immediate ? int32_t(args[2]) : 0,indexed,range))
            return false;
        if (immediate) {
            const uint32_t indexSize=!indexed ? 0 : args[6]==D3DFMT_INDEX16 ? 2 : args[6]==D3DFMT_INDEX32 ? 4 : 0;
            const auto vertices=indexed ? uint64_t(args[2])+args[3] : range.count;
            const auto data=args[indexed ? 7 : 3];
            if (!data || (indexed && !args[5]) ||
                !fo2guest::inlineGeometry(range,args[indexed ? 8 : 4],vertices,indexSize)) return false;
            copyPair(c,pointer(data),range.vertexBytes,indexed ? pointer(args[5]) : nullptr,range.indexBytes);
            shadow->buffers.streams[0]={};
            if (indexed) {
                shadow->buffers.indices.reset();
                shadow->buffers.indexValid=false;
            }
        } else if (!indexed) {
            static const bool sparks=[]{const char* e=std::getenv("FO2_SPARKS");return !(e&&e[0]=='0');}();
            if (!sparks && particleStrip(args[1],range.count)) return true;
        }
        c.op=OpDraw;c.store(fo2render::DrawPacket(range));
        c.sampling=materialScope.publish(arenaIndex);
        if (c.sampling) ++passStats.rawLocal;
    }
    push(c);return true;
}
// Guest outputs and handle creation cannot be replayed as setters.
void invalidateReplay(){
}
// A recorded setter never changes the live cache. Reads during recording
// therefore see the same state as the render thread's active device.
bool readState(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    using F=fo2render::StateField;
    auto& sh=*shadow;
    fo2render::StateRead read{F::None};
    const void* cached=nullptr;
    uint32_t out=0,bytes=4;
    Kind kind{};
    switch(method){
    case 45:read={F::Transform,0,args[1]};out=args[2];*count=3;break;
    case 50:read.field=F::Material;out=args[1];*count=2;break;
    case 64:read={F::Texture,args[1]};kind=Kind::Texture;out=args[2];*count=3;break;
    case 88:read.field=F::Declaration;kind=Kind::Declaration;out=args[1];*count=2;break;
    case 93:read.field=F::VertexProgram;kind=Kind::VertexShader;out=args[1];*count=2;break;
    case 101:
        if(!args[3] || !args[4])return false;
        read={F::Stream,args[1]};kind=Kind::VertexBuffer;out=args[2];*count=5;break;
    case 103:read={F::StreamRate,args[1]};out=args[2];*count=3;break;
    case 105:read.field=F::Indices;kind=Kind::IndexBuffer;out=args[1];*count=2;break;
    case 108:read.field=F::PixelProgram;kind=Kind::PixelShader;out=args[1];*count=2;break;
    case 97:case 99:case 112:case 114:
        read={method==97 ? F::VertexInt : method==99 ? F::VertexBool :
              method==112 ? F::PixelInt : F::PixelBool,args[1],0,args[3]};
        out=args[2];*count=4;break;
    case 48:
        read.field=F::Viewport;out=args[1];*count=2;bytes=sizeof viewportShadow;
        if(viewportKnown)cached=&viewportShadow;
        break;
    case 76:
        read.field=F::Scissor;out=args[1];*count=2;bytes=sizeof(RECT);break;
    case 58:
        read={F::Raster,0,args[1]};out=args[2];*count=3;
        if(read.key<256 && sh.rsValid[read.key])cached=&sh.rs[read.key];
        break;
    case 66:case 68:
        read={method==66 ? F::TextureStage : F::Sampler,args[1],args[2]};out=args[3];*count=4;
        // Fixed-function texture stages are queried on the compatibility device.
        if(method==68 && read.slot<16 && read.key<16 && sh.ssValid[read.slot][read.key])
            cached=&sh.ss[read.slot][read.key];
        if (method==68) {
            if (auto local=materialScope.sampler(read.slot,read.key)) cached=local;
        }
        break;
    case 90:
        read.field=F::VertexFormat;out=args[1];*count=2;
        if(sh.fvfValid)cached=&sh.fvf;
        break;
    case 95:case 110:{
        const bool vertex=method==95;
        read={vertex ? F::VertexFloat : F::PixelFloat,args[1],0,args[3]};out=args[2];*count=4;
        const auto limit=vertex ? 256u : 32u;
        if(read.slot<limit && read.count<=limit-read.slot){
            const auto* valid=vertex ? sh.vscValid : sh.pscValid;
            if(std::all_of(valid+read.slot,valid+read.slot+read.count,[](bool v){return v;}))
                cached=vertex ? sh.vsc[read.slot] : sh.psc[read.slot];
        }
        bytes=read.count*16;
        break;
    }
    default:return false;
    }
    if(!out)return false;
    invalidateReplay();
    if (kind!=Kind{}) {
        BackendBinding binding;
        bool known=true;
        const auto* pipeline=read.field==F::Declaration ? &sh.decl :
                             read.field==F::VertexProgram ? &sh.vs :
                             read.field==F::PixelProgram ? &sh.ps : nullptr;
        const auto* local=read.field==F::Texture ? materialScope.texture(read.slot) : nullptr;
        if (local) binding.texture=*local;
        else if (read.field==F::Texture && read.slot<sh.textures.size() && sh.textures[read.slot].known) {
            binding.texture=sh.textures[read.slot].storage;
        } else if (pipeline && pipeline->known) {
            binding.pipeline=pipeline->storage;
        } else if (read.field==F::Indices && sh.buffers.indexValid) {
            binding.geometry=sh.buffers.indices;
        } else if (read.field==F::Stream && read.slot<sh.buffers.streams.size() &&
                   sh.buffers.streams[read.slot].valid) {
            const auto& stream=sh.buffers.streams[read.slot];
            binding.geometry=stream.storage;
            binding.offset=stream.offset;
            binding.stride=stream.stride;
        } else {
            known=false;
            ++stateStats.reads;++statSyncs;
            submitFunction([&]{
                if (!backendReadBinding(commandContext,read,binding)) *result=D3DERR_INVALIDCALL;
            },false);
            if (*result) { write(out,0);return true; }
        }
        if (known) ++stateStats.cached;
        if (read.field==F::Stream) {
            write(args[3],binding.offset);
            write(args[4],binding.stride);
        }
        if (read.field==F::Texture) write(out,publishTexture(std::move(binding.texture)));
        else if (pipeline) write(out,publishProgram(std::move(binding.pipeline)));
        else write(out,publishGeometry(std::move(binding.geometry)));
        return true;
    }
    if(cached){
        std::memcpy(pointer(out),cached,bytes);
        ++stateStats.cached;
    }else{
        ++stateStats.reads;++statSyncs;
        submitFunction([&]{
            if (!backendReadState(commandContext,read,pointer(out))) *result=D3DERR_INVALIDCALL;
        },false);
        if(!*result && method==48){
            std::memcpy(&viewportShadow,pointer(out),sizeof viewportShadow);viewportKnown=true;
        }
    }
    return true;
}
void updateBlockViewport(uint32_t handle,bool restore) {
    auto vb=blockViewports.find(handle);
    if (vb==blockViewports.end()) {
        if (restore) viewportKnown=false;
    } else if (vb->second.has) {
        if (restore) { viewportKnown=vb->second.known;viewportShadow=vb->second.value; }
        else { vb->second.known=viewportKnown;vb->second.value=viewportShadow; }
    }
}

bool queueBlock(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    using A=fo2render::BlockAction;
    using S=fo2render::StateScope;
    if(method==4 || method==5){
        Object* block=cachedObject(args[0]);if(!block||block->kind!=Kind::StateBlock)return false;
        if(method==5) {
            forgetShadow();
            scissorKnown=scissorEnabledKnown=false;
        }
        updateBlockViewport(args[0],method==5);
        Cmd c{};c.op=OpStateBlock;
        c.detail=uint16_t(method==4 ? fo2render::BlockAction::Capture : fo2render::BlockAction::Apply);
        c.context=nullptr;c.snapshot=block->snapshot;
        if (!c.snapshot) return false;
        *count=1;push(c);++stateStats.blocks;return true;
    }
    const bool begin=method==60,finish=method==61;
    *count=begin ? 1 : finish ? 2 : 3;
    const auto out=begin ? 0u : args[*count-1];
    if((begin && recordingBlock) || (finish && !recordingBlock) || (!begin && !out) ||
       (method==59 && (args[1]<D3DSBT_ALL || args[1]>D3DSBT_VERTEXSTATE))){
        // Direct hooks can only return success. Let normal dispatch report errors.
        if(!result)return false;
        invalidateReplay();
        if(out)write(out,0);
        *result=D3DERR_INVALIDCALL;
        return true;
    }
    invalidateReplay();
    Cmd c{};c.op=OpStateBlock;c.context=commandContext;c.snapshot=nullptr;
    if(begin){
        c.detail=uint16_t(A::Begin);
        recordingBlock=true;recorded={};
    }else{
        auto block=backendAllocateSnapshot(static_cast<DeviceHandle*>(deviceNative));
        c.snapshot=block.get();
        const auto handle=publishSnapshot(std::move(block));
        if(finish){
            c.detail=uint16_t(A::Finish);
            recordingBlock=false;
            blockViewports[handle]=recorded;
        }else{
            c.detail=uint16_t(A::Snapshot);
            c.a[0]=uint32_t(args[1]==D3DSBT_PIXELSTATE ? S::Pixel :
                            args[1]==D3DSBT_VERTEXSTATE ? S::Vertex : S::All);
            blockViewports[handle]={args[1]!=D3DSBT_PIXELSTATE,viewportKnown,viewportShadow};
        }
        write(out,handle);
    }
    push(c);++stateStats.blocks;
    return true;
}
// Storage is borrowed until the ordered release. Decode all guest pointers
// here so even rectangles on the game's stack can be reused immediately.
bool queueSurfaceTransfer(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result) {
    auto* a=cachedObject(args[1]);
    auto* b=cachedObject(args[method==32 ? 2 : 3]);
    if (!a || !b || !a->surface || !b->surface || a->surface==b->surface) return false;
    auto& from=*a->surface->view;
    auto& to=*b->surface->view;
    using Transfer=fo2render::SurfaceTransfer;
    Transfer transfer{Transfer::Kind::Readback};
    if (method!=32) {
        RECT src{},dst{};
        if (args[2]) std::memcpy(&src,pointer(args[2]),sizeof src);
        if (method==30) {
            POINT point{};
            if (args[4]) std::memcpy(&point,pointer(args[4]),sizeof point);
            transfer=fo2guest::uploadRegion(from,args[2] ? &src : nullptr,&point);
        } else {
            if (args[4]) std::memcpy(&dst,pointer(args[4]),sizeof dst);
            transfer=fo2guest::blitRegion(from,args[2] ? &src : nullptr,to,args[4] ? &dst : nullptr,
                                         args[5]==D3DTEXF_LINEAR);
        }
    }
    if (!backendCanTransfer(transfer,a->surface,b->surface)) return false;
    Cmd c{};c.op=OpTransfer;c.obj=a->surface;c.obj2=b->surface;
    c.store(transfer);
    dropSurfaceShadows(0);
    *count=method==30 ? 5 : method==32 ? 3 : 6;
    push(c);*result=D3D_OK;return true;
}
// Shared by indirect and lifted resource calls.
bool queueSurfaceDevice(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    if(method==30||method==32||method==36){
        // A later lock of a plain readback surface waits for queued writes.
        if(method==36){
            auto* obj=cachedObject(args[0]);
            if (!obj || obj->kind!=Kind::Device) return false;
            std::lock_guard<std::recursive_mutex> lock(objectsMutex);
            *count=7;*result=createPlainSurface(static_cast<DeviceHandle*>(obj->native),args);
            return true;}
        return queueSurfaceTransfer(method,args,count,result);
    }
    if(method==34)return queueSurfaceTransfer(method,args,count,result);
    if (asyncTargetsOn() && ((method==38 && args[1]==0) || method==40)) {
        const bool depth=method==40;
        const auto& binding=depth ? depthBinding : colorBinding;
        const auto out=args[depth ? 1 : 2];
        if (!binding.known || !out) return false;
        *count=depth ? 2 : 3;
        const auto handle=publishSurface(binding.storage);
        write(out,handle);
        if (depth) retainInitialDepthDescriptor(out,handle);
        *result=handle ? D3D_OK : D3DERR_NOTFOUND;
        return true;
    }
    return false;
}

// Both the lifted producer and the compatibility dispatcher borrow the
// same storage. Queue the copy before either handle can be retired.
bool copyTexture(uint32_t source,uint32_t destination) {
    auto* src=cachedObject(source);
    auto* dst=cachedObject(destination);
    if (!src || !dst || !backendCanCopyTexture(src->texture,dst->texture)) return false;
    Cmd c{};c.op=OpTextureCopy;c.obj=src->texture;c.obj2=dst->texture;
    // The following unlock/release commands retire their objects in FIFO order.
    dropSurfaceShadows(destination);
    push(c);
    return true;
}

bool queueTextureCopy(const uint32_t* args,uint32_t* count,uint32_t* result) {
    if (!copyTexture(args[1],args[2])) return false;
    *count=3;*result=D3D_OK;
    return true;
}

static std::shared_ptr<fo2render::Image> textureImage(uint32_t handle,uint32_t descriptor) {
    auto* object=cachedObject(handle);
    if (!object || !descriptor || object->descriptor!=descriptor ||
        (object->kind!=Kind::Texture && object->kind!=Kind::Cube)) return {};
    return backendImage(object->texture);
}

// The two loaders compare only width and height. Zero signals a declined
// lookup, including an out-of-range mip. Valid extents are at least 1x1.
uint64_t textureExtent(uint32_t handle,uint32_t descriptor,uint32_t level) {
    auto image=textureImage(handle,descriptor);
    if (!image || level>=image->levels || level>=32) return 0;
    const auto width=std::max(1u,image->width>>level);
    const auto height=std::max(1u,image->height>>level);
    return (uint64_t(height)<<32)|width;
}

void queuePresent(bool direct) {
    ++(direct ? frameStats.presented : frameStats.oldPresent);
    Cmd c{};c.op=OpPresent;c.context=commandContext;
    static bool noted=false;if(!noted){noted=true;d3d9NoteGameThread();}
    uint64_t frame=presentsQueued.fetch_add(1)+1;push(c,true);
    if (auditPasses) {
        frameMemory.sample(arenas[arenaIndex].used,arenas[arenaIndex^1].used);
        const auto& groups=sceneGroups[arenaIndex];
        const fo2render::OrderedRasterPass* previous=nullptr;
        size_t passes=0;
        for (const auto& group:groups) {
            passes+=group.pass.get()!=previous;
            previous=group.pass.get();
        }
        frameMemory.report(frame,arenas[0].buf.capacity()+arenas[1].buf.capacity(),groups.size(),passes);
    }
    if (auditPasses && frame%120==0) {
        passAudit.submitted(frame);
        std::fprintf(stderr,"[FO2 MESH SYNC] frame=%llu queries=%u\n",(unsigned long long)frame,meshQueries);
        meshQueries=0;
    }
    if(frame%60==0)sweepSurfaceShadows();
    if (frame%120==0 && fo2scene::coverage::inventory()) {
        std::fprintf(stderr,"[FO2 BINDS] vertices=%u indices=%u elided=%u\n",
                     bindingStats.vertices,bindingStats.indices,bindingStats.elided);
        bindingStats={};
        std::fprintf(stderr,"[FO2 FRAME] presented=%u clear=%u surfaceRefs=%u retired=%u oldPresent=%u oldClear=%u oldSurfaceRefs=%u\n",
                     frameStats.presented,frameStats.clear,frameStats.surfaceRefs,frameStats.retired,
                     frameStats.oldPresent,frameStats.oldClear,frameStats.oldSurfaceRefs);
        frameStats={};
        std::fprintf(stderr,"[FO2 STATE] direct=%u textures=%u constants=%u programs=%u pipeline=%u legacy=%u blocks=%u directBlocks=%u cached=%u reads=%u noTable=%u noSlot=%u tableHits=%u tableMisses=%u otherHandles=%u\n",
            stateStats.direct,stateStats.texture,stateStats.constants,stateStats.program,stateStats.pipeline,stateStats.legacy,stateStats.blocks,stateStats.directBlocks,stateStats.cached,stateStats.reads,
            stateStats.noTable,stateStats.noSlot,stateStats.tableHits,stateStats.tableMisses,stateStats.otherHandles);
        std::fprintf(stderr,"[FO2 MATERIAL PASS] packets=%u fields=%u barriers=%u captures=%u restores=%u binds=%u local=%u ended=%u localDraws=%u rawLocal=%u\n",
                     passStats.packets,passStats.fields,passStats.barriers,passStats.captures,passStats.restores,passStats.binds,
                     passStats.local,passStats.ended,passStats.localDraws,passStats.rawLocal);
        std::fprintf(stderr,"[FO2 REGISTERS] transforms=%u vector=%u rejected=%u verified=%u mismatch=%u stunt=%u\n",
                     registerStats.transforms,registerStats.vector,registerStats.rejected,
                     registerStats.verified,registerStats.mismatch,registerStats.stunt);
        registerStats={};
        const auto& mr=materialRegisterStats;
        std::fprintf(stderr,"[FO2 MATERIAL REGISTERS] vs=%u ps=%u light=%u tint=%u declined=%u verified=%u mismatch=%u\n",
                     mr.vertex,mr.pixel,mr.lighting,mr.tint,mr.declined,mr.verified,mr.mismatch);
        materialRegisterStats={};
        static uint32_t lastHead=0;
        const auto published=head.load(std::memory_order_relaxed);
        std::fprintf(stderr,"[FO2 GROUP FIFO] groups=%u groupPackets=%u groupSteps=%u groupDraws=%u groupUploads=%u groupMaterials=%u\n",
                     groupStats.groups,groupStats.packets,groupStats.steps,groupStats.draws,groupStats.uploads,groupStats.materials);
        const auto fused=passStats.draw+passStats.scene+passStats.state+groupStats.materials;
        std::fprintf(stderr,"[FO2 SCENE FIFO] meshes=%u objects=%u singles=%u inheritedGeometry=%u\n",
                     groupStats.meshes,groupStats.objects,groupStats.singles,groupStats.inheritedGeometry);
        groupStats={};
        std::fprintf(stderr,"[FO2 FIFO] compact=%u slots=%u standalone=%u drawPrefix=%u scenePrefix=%u statePrefix=%u materialBytes=%zu fixedBytes=%zu\n",
                     unsigned(compactMaterials),published-lastHead,passStats.packets-fused,passStats.draw,passStats.scene,passStats.state,
                     compactMaterials ? passStats.fields*sizeof(fo2render::StateUpdate) : passStats.packets*sizeof(fo2render::MaterialPass),
                     passStats.packets*sizeof(fo2render::MaterialPass));
        lastHead=published;
        passStats={};
        stateStats={};
        std::fprintf(stderr,"[FO2 REFS] added=%u released=%u shortcut=%u finalRelease=%u\n",
                     referenceStats.added,referenceStats.released,referenceStats.shortcut,referenceStats.finalRelease);
        referenceStats={};
        if (std::getenv("FO2_AUDIT_LOOPS")) {
            std::lock_guard<std::recursive_mutex> lock(objectsMutex);
            const auto& a=storageAudit;
            std::fprintf(stderr,"[FO2 STORAGE] textures=%u cubes=%u surfaces=%u programs=%u layouts=%u blocks=%u geometry=%u legacy=%u\n",
                         a.textures,a.cubes,a.surfaces,a.programs,a.layouts,a.blocks,a.geometry,a.legacy);
        }
        std::fprintf(stderr,"[FO2 RESOURCES] buffers=%u textures=%u locks=%u unlocks=%u rects=%u uploads=%u slow=%u openRects=%zu groupWrites=%u mipBegins=%u mipEnds=%u orderedMaps=%u mipReads=%u pinnedMips=%u copiedMips=%u pinnedBytes=%llu\n",
                     resourceStats.buffers,resourceStats.textures,resourceStats.locks,resourceStats.unlocks,
                     resourceStats.rects,resourceStats.uploads,resourceStats.slow,texLocks.size(),resourceStats.groupWrites,
                     resourceStats.mipBegins,resourceStats.mipEnds,resourceStats.orderedMaps,resourceStats.mipReads,resourceStats.pinnedMips,
                     resourceStats.copiedMips,(unsigned long long)resourceStats.pinnedBytes);
        resourceStats={};
        std::fprintf(stderr,"[FO2 SURFACES] queries=%u levels=%u locks=%u copies=%u targets=%u transfers=%u slow=%u targetPairs=%u mipTargets=%u cubeTargets=%u levelCounts=%u extents=%u textureCopies=%u\n",
                     surfaceStats.queries,surfaceStats.levels,surfaceStats.locks,surfaceStats.copies,
                     surfaceStats.targets,surfaceStats.transfers,surfaceStats.slow,surfaceStats.targetPairs,
                     surfaceStats.mipTargets,surfaceStats.cubeTargets,
                     surfaceStats.levelCounts,surfaceStats.extents,surfaceStats.textureCopies);
        surfaceStats={};
    }
    if(frame%240==0){static uint64_t f0=0,s0=0;
        static uint32_t p0=0;
        const auto published=head.load(std::memory_order_relaxed);
        std::fprintf(stderr,"[D3D9 queue] per frame: queued=%.0f filtered=%.0f sync=%.1f\n",(published-p0)/240.0,(filtered-f0)/240.0,(statSyncs-s0)/240.0);
        f0=filtered;p0=published;s0=statSyncs;
        std::fprintf(stderr," (async buffer creates %llu, releases %llu, texture creates %llu so far)\n",(unsigned long long)statAsyncCreates,(unsigned long long)statAsyncReleases,(unsigned long long)statAsyncTextureCreates);}
    // At most one frame in flight: wait for the previous Present, then reuse its arena.
    // The wait releases the guest machine so the game's other threads (sound) can run meanwhile.
    d3d9BridgeWaitWithoutMachine([&]{nfsEmulatePace();waitDone([&]{return presentsDone.load(std::memory_order_acquire)+1>=frame;},50,0);});
    reclaimMips();
    arenaIndex^=1;arenas[arenaIndex].used=0;
    materialPages[arenaIndex].reset();
    groupPages[arenaIndex].reset();
    singlePages[arenaIndex].reset();
    materialScope.reset(arenaIndex);
    if (auditPasses && frame>1)
        passAudit.handoff(postGates[arenaIndex],sceneGroups[arenaIndex],frame-1);
    sceneGroups[arenaIndex].clear();
    uploadPins[arenaIndex].clear();
    texturePins[arenaIndex].clear();
    targetPins[arenaIndex].clear();
    // Only the previous arena has crossed its Present fence.
    if (auditPasses && frame>1) passAudit.complete(postGates[arenaIndex],frame-1);
    const bool retainPost=postGates[arenaIndex].needsGuestPost(postFailed);
    if (retainPost!=postFailed) {
        postFailed=retainPost;
        std::fputs(retainPost ? "[FO2 POST] Native HDR did not start, restoring guest postprocessing\n"
                              : "[FO2 POST] Native HDR resumed\n",stderr);
    }
    postGates[arenaIndex]={};
}

// Save any return values before this call. The handle and its parent
// may disappear together, with both native releases ordered after draws.
bool queueLastRelease(uint32_t handle,Object& object) {
    if (object.references!=1) return false;
    switch (object.kind) {
    case Kind::StateBlock: blockViewports.erase(handle);break;
    case Kind::VertexShader: case Kind::PixelShader:
    case Kind::Declaration: case Kind::D3D9:break;
    case Kind::Surface: case Kind::Texture: case Kind::Cube:
        if (hasGuestMapping(handle)) return false;
        [[fallthrough]];
    case Kind::VertexBuffer: case Kind::IndexBuffer:
        if (!asyncBuffersOn()) return false;
        break;
    default: return false;
    }
    --object.references;
    retireQueued(handle);
    ++statAsyncReleases;
    return true;
}

bool rememberDevice(uint32_t handle) {
    // The game has one device: remember its handle -> native mapping (deviceHandle, deviceNative).
    const uint64_t curEpoch=handlesRetiredEpoch.load(std::memory_order_acquire);
    if(handle!=deviceHandle||deviceHandleEpoch!=curEpoch){
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        auto found=objects.find(handle);if(found==objects.end()||found->second.kind!=Kind::Device)return false;
        if (deviceSerial!=found->second.serial) resetBindings();
        deviceDescriptor=found->second.descriptor;
        deviceSerial=found->second.serial;
        commandContext=backendCommandContext(found->second.native);
        if (!commandContext) return false;
        deviceHandle=handle;deviceNative=found->second.native;deviceHandleEpoch=curEpoch;
    }
    return true;
}

bool tryDeferImpl(uint32_t kind,uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    *result=0;
    if(!shadow)forgetShadow();
    // Intermediate changes never leave the guest thread.
    if(method==1||method==2){
        Object* op=cachedObject(args[0]);if(!op||static_cast<uint32_t>(op->kind)!=kind)return false;
        Object& o=*op;
        if(kind==5) ++frameStats.oldSurfaceRefs;
        if(method==2&&o.references<=1){
            if (!queueLastRelease(args[0],o)) return false;
            *count=1;*result=0;return true;
        }
        if(method==1){*count=1;*result=++o.references;return true;}
        *count=1;*result=--o.references;return true;
    }
    // ImageHandle::GetLevelCount (~1 a race frame in FlatOut 2): fixed when the texture was created.
    if(kind==3&&method==13&&asyncTargetsOn()){
        Object* o=cachedObject(args[0]);
        if(o&&o->kind==Kind::Texture){*count=1;*result=backendImage(o->texture)->levels;return true;}
    }
    if(kind==2){
        if (!rememberDevice(args[0])) return false;
        if(method==31)return queueTextureCopy(args,count,result);
        if(method==26||method==27)return createBufferAsync(deviceNative,method,args,count,result);
        if(method==23)return createTextureAsync(deviceNative,args,count,result);
        if(method>=59 && method<=61)return queueBlock(method,args,count,result);
        if(readState(method,args,count,result))return true;
        if(method==16){
            resetBindings();
            viewportKnown=false;
        }
        if(method==30 || method==32 || method==34 || method==36 || method==38 || method==40)
            return queueSurfaceDevice(method,args,count,result);
        if(method!=17){
            const bool queued=queueDeviceCall(method,args,count,commandContext);
            // queueState updates the cache only for supported target slots.
            if (!queued && method==37 && !args[1]) { colorBinding={};viewportKnown=false; }
            if (!queued && method==39) depthBinding={};
            return queued;
        }
        if (args[4] || deviceResetPending || !hostWindow.load()) return false;
        *count=5;
        queuePresent(false);
        return true;
    }
    if ((kind==5 && method==12) || ((kind==3 || kind==4) && (method==17 || method==18))) {
        auto* obj=cachedObject(args[0]);
        if (!obj || uint32_t(obj->kind)!=kind) return false;
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        *count=fo2guest::surfaceWords(kind,method);
        *result=querySurfaceObject(kind,method,*obj,args);
        return true;
    }
    if(kind==5&&(method==13||method==14))return surfaceLockAsync(method,args,count,result);
    if(kind==3&&(method==19||method==20)){dropSurfaceShadows(args[0]);return textureLockAsync(method,args,count,result);}
    if((kind==6||kind==7)&&method==11)return lockBufferAsync(kind,args,count,result);
    if((kind==6||kind==7)&&method==12)return unlockBufferAsync(kind,args,count,result);
    if(kind==11&&(method==4||method==5))return queueBlock(method,args,count,result);
    return false;
}
bool tryDefer(uint32_t kind,uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    const bool ok=tryDeferImpl(kind,method,args,count,result);
    if (ok) fo2guest::inventory::record(fo2guest::inventory::Route::deferred,kind,method);
    return ok;
}
}  // namespace rt
// NFSU2_D3D_SHORTCUTS=0: generic path only.
extern "C" int nfsD3dShortcutsEnabled(){static const bool on=[]{const char* e=std::getenv("NFSU2_D3D_SHORTCUTS");return !(e&&e[0]=='0');}();return on;}
// AddRef/Release of textures and buffers (D3DX changes a texture's count every time an effect sets it: ~1500 calls
// a frame). Last releases transfer the native owner to the shared FIFO.
// A zero result declines without changing ownership. Preserve both the
// lifted table register (high word) and the guest reference count (EAX).
uint64_t fo2ResourceRef(uint32_t handle,bool release) {
    using namespace rt;
    if (!enabled) return 0;
    auto* o=cachedObject(handle);
    if (!o || !o->descriptor || !o->references) return 0;
    const bool surface=o->kind==Kind::Surface;
    switch (o->kind) {
    case Kind::VertexShader:case Kind::PixelShader:
    case Kind::Device:case Kind::D3D9:case Kind::StateBlock:case Kind::Declaration:
    case Kind::Surface:case Kind::Texture:case Kind::Cube:
    case Kind::VertexBuffer:case Kind::IndexBuffer:break;
    default:return 0;
    }
    const auto table=uint64_t(o->descriptor)<<32;
    uint32_t refs=0;
    if (release && o->references==1) {
        // A device may own the active presentation chain. Leave its
        // final release to the synchronous teardown path.
        if (o->kind==Kind::Device || !queueLastRelease(handle,*o)) return 0;
        if (surface) ++frameStats.retired;
    } else {
        if (!release && o->references==UINT32_MAX) return 0;
        refs=release ? --o->references : ++o->references;
    }
    if (surface) ++frameStats.surfaceRefs;
    else ++(release ? referenceStats.released : referenceStats.added);
    return table | refs;
}
extern "C" int nfsD3dReferenceShortcut(uint32_t kind,uint32_t method,const uint32_t* args,uint32_t* result){
    using namespace rt;
    if(!enabled)return 0;
    Object* object=cachedObject(args[0]);if(!object||static_cast<uint32_t>(object->kind)!=kind)return 0;
    if(method==2&&object->references<=1){++referenceStats.finalRelease;return 0;}
    ++referenceStats.shortcut;
    fo2guest::inventory::record(fo2guest::inventory::Route::shortcut,kind,method);
    if(method==1){*result=++object->references;}else{*result=--object->references;}
    return 1;
}
extern "C" int nfsD3dDeviceCallShortcut(uint32_t method,const uint32_t* args,uint32_t* count){
    using namespace rt;
    if(!enabled||!shadow)return 0;
    if(args[0]!=deviceHandle||deviceHandleEpoch!=handlesRetiredEpoch.load(std::memory_order_acquire))return 0;
    if(method==17||method==23||method==26||method==27)return 0;   // Present and the creations: generic path
    if(!queueDeviceCall(method,args,count,commandContext))return 0;
    fo2guest::inventory::record(fo2guest::inventory::Route::shortcut,2,method);
    return 1;
}
#endif
