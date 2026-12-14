// Guest-side ABI translation and the render FIFO. Asynchronous draws,
// transfers, state changes and presentation use native commands. Guest
// pointers are resolved or copied before submission. Queries requiring
// immediate results still use the synchronous compatibility dispatcher.
// The guest may build one frame ahead.
#if defined(NFS_R36S)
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
int arenaIndex=0;
// Stable addresses while the previous frame is consumed. Release after the
// existing Present fence, even for groups that never emitted a draw.
struct SceneGroup {
    fo2scene::Packet packet;
    fo2render::SceneImages images;
    fo2scene::PostGate* post;
};
std::deque<SceneGroup> sceneGroups[2];
fo2scene::PostGate postGates[2];
bool postFailed=false;

// Redundant-call filter on the game thread. The game re-sets the same render/sampler/stage states,
// shaders and textures constantly (~18k state calls per race frame); a shadow of what was last queued
// drops repeats before they cost a queue slot and render-thread work. The shadow is forgotten at every
// synchronous call (state blocks, Reset, ...) and every state-block Apply, which change device state
// behind it; handles also carry handlesRetiredEpoch so a recreated object at the same handle is never skipped.
struct Shadow {
    uint32_t rs[256];bool rsValid[256];
    uint32_t ss[16][16];bool ssValid[16][16];
    uint32_t tss[8][33];bool tssValid[8][33];
    uint32_t tex[16];uint64_t texEpoch[16];bool texValid[16];
    uint32_t vs,ps,decl,fvf;uint64_t vsE,psE,declE;bool vsValid,psValid,declValid,fvfValid;
    fo2guest::BufferBindings buffers;
    float vsc[256][4];bool vscValid[256];
    float psc[32][4];bool pscValid[32];
};
Shadow* shadow=nullptr;
// Only the validity flags are cleared (~1KB): this runs at every synchronous call (buffer locks, ...).
void forgetShadow(){
    if(!shadow){shadow=new Shadow;std::memset(shadow,0,sizeof(Shadow));return;}
    Shadow& s=*shadow;
    std::memset(s.rsValid,0,sizeof s.rsValid);std::memset(s.ssValid,0,sizeof s.ssValid);std::memset(s.tssValid,0,sizeof s.tssValid);
    std::memset(s.texValid,0,sizeof s.texValid);s.buffers.invalidate();
    std::memset(s.vscValid,0,sizeof s.vscValid);std::memset(s.pscValid,0,sizeof s.pscValid);
    s.vsValid=s.psValid=s.declValid=s.fvfValid=false;
}
uint64_t filtered=0;
// GetViewport (Alien Shooter 2: ~26 a frame) answered from the last viewport set or read, without a synchronous
// call. Unknown after SetRenderTarget (which resets it), a state-block Apply and any other synchronous call.
D3DVIEWPORT9 viewportShadow{};bool viewportKnown=false;
std::unordered_map<uint32_t,GraphicsObject*> plainSurfaces;   // CreateOffscreenPlainSurface handle -> native (surfaceLockAsync)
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
    if(at>a.buf.size()||bytes>a.buf.size()-at){drain();at=0;a.used=0;if(bytes>a.buf.size())a.buf.resize(bytes*2);}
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
void publish(const Cmd& c,bool urgent,uint8_t rayOnly){
    uint32_t h=head.load(std::memory_order_relaxed);
    while(h-tail.load(std::memory_order_acquire)>=queueSize){wake();std::this_thread::yield();}
    // The ring (5 MB) is far larger than the caches, so every slot is a miss: the slots a few calls ahead are fetched for
    // writing now (push was 6% of the game thread in a race). The render thread does the same for reading (loop).
    {const char* ahead=reinterpret_cast<const char*>(&queue[(h+4)&(queueSize-1)]);__builtin_prefetch(ahead,1,3);__builtin_prefetch(ahead+64,1,3);}
    queue[h&(queueSize-1)]=c;
    queue[h&(queueSize-1)].rayOnly=rayOnly;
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
// Guest evaluator eligibility is independent of queued state writes.
bool evaluatingEffect=false;
bool materialPacketsEnabled() {
    static const bool enabled=[] {
        const auto* flag=std::getenv("FO2_EFFECT_PASSES");
        return !flag || std::strcmp(flag,"0");
    }();
    return enabled;
}
struct EffectPassStats {
    unsigned lists=0,shaders=0,declined=0,verified=0,mismatch=0,runs=0,entries=0;
} effectPassStats;
struct EvalStats {
    unsigned native=0,original=0,verified=0,mismatch=0;
    unsigned raster=0,sampler=0,texture=0,program=0,constants=0,nested=0;
} evalStats;
struct RegisterStats {
    unsigned transforms=0,vector=0,rejected=0,verified=0,mismatch=0;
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
struct EvalProbe {
    // Present only for direct game-side constant producers.
    fo2guest::EffectField expected{};
    uint64_t registers=0;
    unsigned calls=0;
    bool matched=false;
    fo2guest::EffectRegisters bank{};
};
thread_local EvalProbe evalProbe;
struct PassStats { unsigned packets=0,fields=0,barriers=0; };
PassStats passStats;
void flushMaterialWrites(bool barrier=false) {
    auto p=pendingPass;
    pendingPass={};
    if (!p.pass || !p.pass->count) return;
    Cmd packet{};
    packet.context=p.context;
    packet.op=OpMaterialPass;
    packet.p0=p.pass;
    publish(packet,false,p.rayOnly);
    ++passStats.packets;
    passStats.fields+=p.pass->count;
    passStats.barriers+=barrier;
}
void prepareMaterialWrites(fo2render::CommandContext* context) {
    if (!context || recordingBlock || !materialPacketsEnabled()) return;
    if (pendingPass.pass && pendingPass.context==context &&
        pendingPass.rayOnly==fo2OffcameraRayOnlyDraw() &&
        pendingPass.pass->count<pendingPass.pass->fields.size()) return;
    flushMaterialWrites();
    auto* storage=allocateData(sizeof(fo2render::MaterialPass));
    pendingPass={new(storage) fo2render::MaterialPass{},context,uint8_t(fo2OffcameraRayOnlyDraw())};
}
void push(const Cmd& c,bool urgent=false) {
    evaluatingEffect=false;
    if (pendingPass.pass) flushMaterialWrites(true);
    publish(c,urgent,uint8_t(fo2OffcameraRayOnlyDraw()));
}
// Transfer the handle's single owner to the FIFO after its last use.
void retireQueued(uint32_t handle){
    retireGuestObject(handle,[](GraphicsObject* native){
        Cmd c{};c.op=OpRelease;c.obj=native;
        c.retire=[](void* object){static_cast<GraphicsObject*>(object)->release();};
        push(c);
    });
}
void drain(){
    evaluatingEffect=false;
    if (pendingPass.pass) flushMaterialWrites(true);
    uint32_t target=head.load(std::memory_order_relaxed);
    wake();
    waitDone([&]{return tail.load(std::memory_order_acquire)==target;},1);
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
};
class DecodePool {
    std::mutex mutex;std::condition_variable workAvailable,jobFinished;
    std::deque<DecodeJob*> queued;std::vector<std::thread> workers;
    static void decode(DecodeJob& job){
        job.pixels=texturePixels(job.mode,job.width,job.height,job.raw,job.size);
    }
    void work(){
        pthread_setname_np(pthread_self(),"dxt-decode");
        std::unique_lock<std::mutex> lock(mutex);
        for(;;){
            workAvailable.wait(lock,[&]{return !queued.empty();});
            DecodeJob* job=queued.front();queued.pop_front();job->started=true;
            lock.unlock();decode(*job);lock.lock();
            job->done=true;jobFinished.notify_all();
        }
    }
public:
    bool enabled(){
        static const unsigned threads=[]{const char* e=std::getenv("NFSU2_DECODE_THREADS");return e?unsigned(std::atoi(e)):2u;}();
        if(threads&&workers.empty()){for(unsigned i=0;i<threads&&i<4;++i)workers.emplace_back([this]{work();});
            for(auto& w:workers)w.detach();}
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
    }
};
DecodePool decodePool;
std::vector<uint8_t> instancePayload;   // nfsD3dDrawInstanced scratch (game thread)
uint64_t statPushed=0,statSyncs=0;
struct BindingStats { unsigned vertices=0,indices=0,elided=0; };
BindingStats bindingStats;
struct StateStats { unsigned scopeBegins=0,scopeEnds=0,scopeParts=0,direct=0,noTable=0,noSlot=0,tableHits=0,tableMisses=0,otherHandles=0,texture=0,constants=0,program=0,pipeline=0,legacy=0,blocks=0,directBlocks=0,cached=0,reads=0; };
StateStats stateStats;
struct ReferenceStats { unsigned added=0,released=0,shortcut=0,finalRelease=0; };
ReferenceStats referenceStats;
struct ResourceStats { unsigned buffers=0,textures=0,locks=0,unlocks=0,rects=0,uploads=0,slow=0; };
ResourceStats resourceStats;
struct SurfaceStats { unsigned queries=0,levels=0,locks=0,copies=0,targets=0,transfers=0,slow=0; };
SurfaceStats surfaceStats;
struct HudRec;void hudRecordInvalidate();extern bool hudRecording;
extern bool capActive,capBad;
extern int passMode;extern bool passConflict;
void dropSurfaceShadows(uint32_t parent);
void submitFunction(std::function<void()> fn,bool invalidate){
    if(hudRecording)hudRecordInvalidate();
    if(!enabled){fn();return;}
    if(invalidate)forgetShadow();
    SyncSlot slot;slot.fn=std::move(fn);
    Cmd c{};c.op=OpFunction;c.sync=&slot;push(c,true);
    waitDone([&]{return slot.done.load(std::memory_order_acquire);});
    if(slot.error)std::rethrow_exception(slot.error);
}

void runOnRenderThread(std::function<void()> fn){submitFunction(std::move(fn),true);}

UINT vertexCount(D3DPRIMITIVETYPE t,UINT n) {
    fo2render::DrawRange range;
    return fo2guest::drawRange(t,0,n,0,false,range) ? range.count : 0;
}
void finishPresent() {
    presentsDone.fetch_add(1,std::memory_order_release);
    {std::lock_guard<std::mutex> l(doneMutex);}
    doneCv.notify_all();
}
// OpInstancedDraw payload: the register numbers (uint16), then the per-instance data from a 16-byte boundary.
inline size_t instanceDataOffset(uint32_t registerCount){return (size_t(registerCount)*2+15)&~size_t(15);}
void exec(const Cmd& c){
    fo2render::RayOnlyScope rayOnly(c.rayOnly);
    switch(c.op){
    case OpPresent:
        backendPresent(c.context);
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
        backendSubmit(c.context,c.load<fo2render::DrawPacket>(),c.p0,c.p1);
        break;
    case OpStateUpdate: {
        backendApplyState(c.context,c.load<fo2render::StateUpdate>());
        break;
    }
    case OpScene: {
        auto& group=*static_cast<const SceneGroup*>(c.p0);
        fo2scene::seededPost=false;
        if (fo2DrawScene(c.context,group.packet,group.images)) {
            if (fo2scene::seededPost) group.post->seeded=true;
        } else if (!fo2scene::unavailable.exchange(true))
            std::fprintf(stderr,"[FO2 NATIVE] Incompatible render target, restoring guest pass loop\n");
        break;
    }
    case OpRelease:c.retire(c.obj);break;
    case OpBufferUpdate: {
        auto* geometry=static_cast<BackendGeometry*>(c.obj);
        if (!geometry->upload(c.a[0],c.p0,c.a[1],c.detail!=0))
            throw std::runtime_error("Invalid queued geometry upload");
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
            auto pixels=job->submitted ? std::move(job->pixels) : texturePixels(job->mode,w,h,raw.data(),raw.size());
            if (!target.storage->uploadRGBA(target.level,w,h,pixels.data(),pixels.size()))
                throw std::runtime_error("Invalid decoded texture upload");
        } else {
            std::unique_ptr<fo2render::PixelTarget> target(static_cast<fo2render::PixelTarget*>(c.obj));
            if (!target->upload({c.p0,c.a[1],c.a[2],c.a[3],c.a[4]}))
                throw std::runtime_error("Invalid pixel upload target");
        }
        break;
    }
    case OpMaterialPass:
        backendMaterialPass(c.context,*static_cast<const fo2render::MaterialPass*>(c.p0));
        break;
    case OpStateBlock: {
        const auto action=fo2render::BlockAction(c.detail);
        backendStateBlock(c.context,c.snapshot,action,fo2render::StateScope(c.a[0]));
        // A grouped Capture/Apply borrows its remaining snapshots in FIFO
        // order. Only the guest adapter knows which effect selected them.
        for (unsigned i=0;i<c.a[1];++i) {
            fo2render::StateSnapshot* part;
            std::memcpy(&part,static_cast<const uint8_t*>(c.p0)+i*sizeof part,sizeof part);
            backendStateBlock(nullptr,part,action);
        }
        break;
    }
    case OpInstancedDraw: {
        auto device=c.context;
        const auto range=c.load<fo2render::DrawRange>();
        const uint32_t count=c.detail,instances=c.a[8];
        const auto registers=static_cast<const uint16_t*>(c.p0);
        const auto data=reinterpret_cast<const float*>(static_cast<const uint8_t*>(c.p0)+instanceDataOffset(count));
        for(uint32_t i=0;i<instances;++i){  // no instanced variant: the same draws one by one
            for(uint32_t j=0;j<count;++j)backendApplyState(device,{fo2render::StateField::VertexFloat,registers[j],0,1,nullptr,data+(size_t(i)*count+j)*4});
            backendSubmit(device,fo2render::DrawPacket(range));
        }
        break;}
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
    while(running.load(std::memory_order_acquire)){
        uint32_t t=tail.load(std::memory_order_relaxed);
        if(t==head.load(std::memory_order_acquire)){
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
        try{exec(c);}catch(const std::exception& e){
            static bool reported=false;
            if(!reported){reported=true;NFS_RUNTIME_LOG(ANDROID_LOG_ERROR,"NFSU2","Metal rendering failed; stopping guest: %s",e.what());}
            // A failed Present must still release the producer's frame wait.
            if(c.op==OpPresent)finishPresent();
            requestGuestRuntimeStop();
        }
        tail.store(t+1,std::memory_order_release);
        if(prof){
            struct Acc{uint64_t ns=0,n=0,slow=0,slowNs=0;};static Acc acc[OpCount][160];static auto last=std::chrono::steady_clock::now();static uint64_t lastPresents=0;
            const auto p1=std::chrono::steady_clock::now();const uint64_t d=std::chrono::duration_cast<std::chrono::nanoseconds>(p1-p0).count();
            Acc& a=acc[pop][pmethod<160?pmethod:159];a.ns+=d;++a.n;if(d>300000){++a.slow;a.slowNs+=d;}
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
struct BufferShadow {uint32_t guest=0,size=0,offset=0,lockSize=0,flags=0;bool locked=false;bool dynamic=false;bool touched=false;uint32_t temp=0;};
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
    // DISCARD invalidates the whole vertex/index buffer, not just the lock
    // interval. Otherwise the permanent guest mirror re-uploads stale slots.
    if(args[4]&D3DLOCK_DISCARD)std::memset(pointer(sh.guest),0,sh.size);
    sh.offset=offset;sh.lockSize=size;sh.flags=args[4];sh.locked=true;
    write(args[3],sh.guest+offset);*result=D3D_OK;return true;
}
void queueBufferUpload(BackendGeometry* geometry,const BufferShadow& sh,const void* source){
    if (!geometry) throw std::runtime_error("Missing native geometry on unlock");
    Cmd c{};
    c.op=OpBufferUpdate;
    // OpRelease for this wrapper always follows its pending uploads.
    c.obj=geometry;
    c.a[0]=sh.offset;c.a[1]=sh.lockSize;c.detail=(sh.flags&D3DLOCK_DISCARD)!=0;
    c.p0=copyData(source,sh.lockSize);
    push(c);
}
bool unlockBufferAsync(uint32_t kind,const uint32_t* args,uint32_t* count,uint32_t* result){
    auto it=bufferShadows.find(args[0]);if(it==bufferShadows.end())return false;
    BufferShadow& sh=it->second;
    if(!sh.dynamic){
        if(!sh.temp||!sh.locked)return false;
        *count=1;sh.locked=false;*result=D3D_OK;
        Object* o=cachedObject(args[0]);
        if(o)queueBufferUpload(o->geometry,sh,pointer(sh.temp));
        if (fo2scene::tracking()) fo2scene::resources.upload(args[0],kind==7,sh.size,sh.offset,
            pointer(sh.temp),sh.lockSize,sh.flags&D3DLOCK_DISCARD,false);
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
// Texture uploads (streamed world textures while driving): LockRect/UnlockRect of a whole level that was
// never locked before (or is locked with DISCARD) no longer wait for the render thread. Lock hands out a
// zeroed guest buffer (what the synchronous path returns for a fresh level); Unlock queues the bytes, and
// the render thread stores them (DXT shadow + CPU decode for the Mali, which has no DXT) and uploads.
// Each synchronous lock/unlock used to wait for the render thread to finish the whole queued frame: the
// game thread spent 75-165 ms in them on frames that streamed 10-30 textures (NFSU2 HITCH lines, v14).
void prepareDecode(Cmd& c,fo2render::PixelTarget target,std::shared_ptr<CompressedTexture> compressed,bool threaded){
    const auto level=c.a[0];
    target.level=level;
    const auto bytes=compressed->bytes(0,level).size();
    if(bytes!=c.a[1])throw std::runtime_error("Incomplete DXT level upload");
    auto* job=new DecodeJob{compressed->mode(),compressed->mipWidth(level),compressed->mipHeight(level),
                            static_cast<const uint8_t*>(c.p0),bytes,{},std::move(target),false,false,
                            std::move(compressed),threaded};
    c.obj2=job;
    if(threaded)decodePool.submit(job);
}
struct TexLock {uint32_t guest=0,size=0,pitch=0,rows=0,rowBytes=0;};
std::unordered_map<uint64_t,TexLock> texLocks;
std::unordered_set<uint64_t> texTouched;  // texture levels locked at least once: their contents matter
void forgetTextureLocks(uint32_t address){
    for(uint32_t level=0;level<16;++level){
        const uint64_t key=(uint64_t(address)<<32)|level;texTouched.erase(key);
        auto it=texLocks.find(key);if(it!=texLocks.end()){freeGuest(it->second.guest);texLocks.erase(it);}
    }
}
bool textureLockAsync(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    static const bool off=[]{const char* e=std::getenv("NFSU2_ASYNC_TEX");return e&&e[0]=='0';}();
    const uint32_t level=args[1];const uint64_t key=(uint64_t(args[0])<<32)|level;
    if(method==19){
        const uint32_t out=args[2],rect=args[3],flags=args[4];
        Object* o=cachedObject(args[0]);if(!o||o->kind!=Kind::Texture||!o->pixels.storage||!out||level>=16)return false;
        const bool fresh=texTouched.insert(key).second;
        if(off||rect||(flags&D3DLOCK_READONLY)||(!fresh&&!(flags&D3DLOCK_DISCARD))||texLocks.count(key))return false;
        TexLock L;CompressedTexture* ct=o->compressed.texture.get();
        if(ct){if(level>=ct->levels||ct->faces!=1)return false;L.pitch=ct->pitch(level);L.rows=(ct->mipHeight(level)+3)/4;L.rowBytes=L.pitch;}
        else{
            D3DSURFACE_DESC d{};if(FAILED(static_cast<ImageHandle*>(o->native)->GetLevelDesc(level,&d)))return false;
            if(d.Pool==D3DPOOL_DEFAULT||(d.Usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL)))return false;
            try{L.rowBytes=rowBytes(d.Format,d.Width);}catch(...){return false;}
            L.rows=blockCompressed(d.Format)?(d.Height+3)/4:d.Height;L.pitch=(L.rowBytes+3)&~3u;
        }
        const uint64_t bytes=uint64_t(L.pitch)*L.rows;
        if(!bytes||bytes>(8u<<20))return false;
        L.size=uint32_t(bytes);
        L.guest=allocateGuest(L.size);if(!L.guest)return false;std::memset(pointer(L.guest),0,L.size);
        texLocks[key]=L;write(out,L.pitch);write(out+4,L.guest);*count=5;*result=D3D_OK;return true;
    }
    auto it=texLocks.find(key);if(it==texLocks.end())return false;
    TexLock L=it->second;texLocks.erase(it);
    Object* o=cachedObject(args[0]);
    if(o&&o->kind==Kind::Texture){
        Cmd c{};c.op=OpTexUpload;
        c.a[0]=level;c.a[1]=L.size;c.a[2]=L.pitch;c.a[3]=L.rows;c.a[4]=L.rowBytes;
        c.p0=copyData(pointer(L.guest),L.size);
        if(o->compressed.texture)prepareDecode(c,o->pixels,o->compressed.texture,decodePool.enabled());
        else c.obj=new fo2render::PixelTarget{o->pixels.storage,0,level};
        push(c);
    }
    freeGuest(L.guest);*count=2;*result=D3D_OK;return true;
}
// ---- Surface locks without waiting (Alien Shooter 2: its HUD text textures, ~20-45 lock/unlock pairs a frame) ----
// A plain texture level (not a render target, not DXT) gets a guest copy of its pixels, read once through the
// render thread. Its locks hand out that copy at once; an unlock that may have written queues the whole surface
// for upload. The copies are dropped by what can change pixels behind them: the device's copy calls
// (UpdateSurface ... ColorFill), Reset, and a lock of the owning texture. A copy belongs to one native surface:
// a handle reused by another object is caught there (the campaign creates and frees textures by the thousand,
// so a global epoch would refill every copy every frame). FO2_ASYNC_SURFACE_LOCKS=0: the synchronous path.
struct SurfaceShadow {uint32_t guest=0,pitch=0,rows=0,rowBytes=0,bpp=0,flags=0,parent=0,serial=0;GraphicsObject* native=nullptr;bool locked=false,stale=false;fo2render::PixelTarget pixels;};
std::unordered_map<uint32_t,SurfaceShadow> surfaceShadows;
// Both allocators can reuse their addresses; object serial distinguishes lifetimes.
bool surfaceShadowMatches(const SurfaceShadow& shadow,const Object* object){
    return object&&object->kind==Kind::Surface&&shadow.native==object->native&&shadow.serial==object->serial;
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
        if(!it->second.locked&&!surfaceShadowMatches(it->second,o)){freeGuest(it->second.guest);it=surfaceShadows.erase(it);}
        else ++it;
    }
}
// Surfaces from CreateOffscreenPlainSurface: CPU pixels only, so their UnlockRect (the copy of the guest's
// pixels back into the native surface) runs on this thread; their LockRect stays synchronous, since it
// must see a queued GetRenderTargetData. A handle reused by another object leaves the set (sweep).
bool surfaceLockAsync(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    static const bool on=[]{const char* e=std::getenv("FO2_ASYNC_SURFACE_LOCKS");return !(e&&e[0]=='0');}();
    if(!on)return false;
    if(method==14){
        auto plain=plainSurfaces.find(args[0]);
        if(plain!=plainSurfaces.end()){
            Object* o=cachedObject(args[0]);
            if(o && o->kind==Kind::Surface && o->native==plain->second){
                std::lock_guard<std::recursive_mutex> lock(objectsMutex);
                *count=1;*result=guestImageLock(Kind::Surface,o->native,method,args);
                return true;
            }
            plainSurfaces.erase(plain);
        }
    }
    Object* self=cachedObject(args[0]);
    auto found=surfaceShadows.find(args[0]);
    // the handle now names another object: the copy is not its pixels
    if(found!=surfaceShadows.end()&&!found->second.locked&&!surfaceShadowMatches(found->second,self)){
        freeGuest(found->second.guest);surfaceShadows.erase(found);found=surfaceShadows.end();
    }
    if(method==14){  // UnlockRect
        if(found==surfaceShadows.end()||!found->second.locked)return false;
        SurfaceShadow& s=found->second;s.locked=false;
        if(!(s.flags&D3DLOCK_READONLY)&&s.native){
            Cmd c{};c.op=OpSurfaceUpload;
            c.a[1]=s.pitch*s.rows;c.a[2]=s.pitch;c.a[3]=s.rows;c.a[4]=s.rowBytes;
            c.p0=copyData(pointer(s.guest),c.a[1]);
            c.obj=new fo2render::PixelTarget(s.pixels);
            push(c);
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
        auto native=static_cast<SurfaceHandle*>(o->native);
        D3DSURFACE_DESC d{};if(FAILED(native->GetDesc(&d))||d.Usage||blockCompressed(d.Format))return false;
        SurfaceShadow s;
        try{s.rowBytes=rowBytes(d.Format,d.Width);}catch(...){return false;}
        s.bpp=s.rowBytes/d.Width;s.pitch=(s.rowBytes+3)&~3u;s.rows=d.Height;
        const size_t bytes=size_t(s.pitch)*s.rows;if(!bytes||bytes>(256u<<10))return false;
        s.guest=allocateGuest(uint32_t(bytes));if(!s.guest)return false;
        uint8_t* dst=static_cast<uint8_t*>(pointer(s.guest));bool ok=false;
        s.pixels=o->pixels;
        runOnRenderThread([&]{ok=s.pixels.read(dst,bytes,s.pitch);});
        if(!ok){freeGuest(s.guest);return false;}
        s.native=o->native;s.parent=o->parent;s.serial=o->serial;found=surfaceShadows.emplace(args[0],s).first;
    }
    SurfaceShadow& s=found->second;if(s.locked)return false;
    uint32_t offset=0;
    if(rect){const RECT* r=static_cast<const RECT*>(pointer(rect));offset=uint32_t(r->top)*s.pitch+uint32_t(r->left)*s.bpp;}
    s.locked=true;s.flags=flags;
    write(out,s.pitch);write(out+4,s.guest+offset);*count=4;*result=D3D_OK;return true;
}
// Redundant state calls (same value as last queued): true = drop it (count set). Otherwise the shadow is
// updated, as the caller queues the call (none of these methods can fail to queue afterwards, except
// Set*ShaderConstantF with a null pointer, which is checked first).
inline bool filterState(uint32_t method,const uint32_t* args,uint32_t* count){
    Shadow& sh=*shadow;
    switch(method){
    case 57:*count=3;if(args[1]<256){if(sh.rsValid[args[1]]&&sh.rs[args[1]]==args[2])return true;sh.rs[args[1]]=args[2];sh.rsValid[args[1]]=true;}return false;
    case 65:*count=3;
        if(args[1]<16){if(sh.texValid[args[1]]&&sh.tex[args[1]]==args[2]&&sh.texEpoch[args[1]]==handlesRetiredEpoch)return true;
            sh.tex[args[1]]=args[2];sh.texEpoch[args[1]]=handlesRetiredEpoch;sh.texValid[args[1]]=true;}
        return false;
    case 67:*count=4;if(args[1]<8&&args[2]<33){uint32_t& v=sh.tss[args[1]][args[2]];bool& ok=sh.tssValid[args[1]][args[2]];
        if(ok&&v==args[3])return true;v=args[3];ok=true;}return false;
    case 69:*count=4;if(args[1]<16&&args[2]<16){uint32_t& v=sh.ss[args[1]][args[2]];bool& ok=sh.ssValid[args[1]][args[2]];
        if(ok&&v==args[3])return true;v=args[3];ok=true;}return false;
    case 87:*count=2;if(sh.declValid&&sh.decl==args[1]&&sh.declE==handlesRetiredEpoch)return true;
        sh.decl=args[1];sh.declE=handlesRetiredEpoch;sh.declValid=true;sh.fvfValid=false;return false;
    case 89:*count=2;if(sh.fvfValid&&sh.fvf==args[1])return true;sh.fvf=args[1];sh.fvfValid=true;sh.declValid=false;return false;
    case 92:*count=2;if(sh.vsValid&&sh.vs==args[1]&&sh.vsE==handlesRetiredEpoch)return true;
        sh.vs=args[1];sh.vsE=handlesRetiredEpoch;sh.vsValid=true;return false;
    case 107:*count=2;if(sh.psValid&&sh.ps==args[1]&&sh.psE==handlesRetiredEpoch)return true;
        sh.ps=args[1];sh.psE=handlesRetiredEpoch;sh.psValid=true;return false;
    case 100:*count=5;return sh.buffers.redundantStream(args[1],args[2],args[3],args[4],handlesRetiredEpoch);
    case 104:*count=2;return sh.buffers.redundantIndices(args[1],handlesRetiredEpoch);
    }
    return false;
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
    auto* native=backendCreateGeometry(method==27,args[1],args[2],args[3],static_cast<D3DPOOL>(args[4]));
    if(!native)return false;
    const uint32_t handle=wrap(native,method==26?Kind::VertexBuffer:Kind::IndexBuffer);
    write(args[5],handle);
    // A new buffer's contents are zeros: give dynamic ones their lock shadow now, so the first Lock does not
    // read the contents back through the render thread (lockBufferAsync).
    BufferShadow sh;sh.size=args[1];sh.dynamic=(args[2]&D3DUSAGE_DYNAMIC)&&sh.size<=(4u<<20);
    if(sh.dynamic){sh.guest=allocateGuest(sh.size);if(sh.guest)std::memset(pointer(sh.guest),0,sh.size);else sh.dynamic=false;}
    if(sh.dynamic)bufferShadows[handle]=sh;
    *count=7;*result=D3D_OK;++statAsyncCreates;return true;
}
// ---- Textures created without waiting for the render thread ----
// Create the CPU-side texture object without draining the render queue. Render targets and depth
// textures use synchronous creation. NFSU2_ASYNC_TEXTURES=0 disables deferred creation.
uint64_t statAsyncTextureCreates=0;
static bool asyncTexturesOn(){static const bool on=[]{const char* e=std::getenv("NFSU2_ASYNC_TEXTURES");return !(e&&e[0]=='0');}();return on;}
bool createTextureAsync(GraphicsObject* deviceObject,const uint32_t* args,uint32_t* count,uint32_t* result){
    // CreateTexture(device, width, height, levels, usage, format, pool, out texture, shared handle)
    const uint32_t width=args[1],height=args[2],levels=args[3],usage=args[4],outTexture=args[7],sharedHandle=args[8];
    const auto requestedFormat=static_cast<D3DFORMAT>(args[5]);const auto pool=static_cast<D3DPOOL>(args[6]);
    if(!asyncTexturesOn()||sharedHandle||!outTexture||!width||!height||(usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL)))return false;
    // This path decodes DXT uploads on the CPU and uses an RGBA texture.
    const D3DFORMAT nativeFormat=compressedFormat(requestedFormat)?D3DFMT_A8B8G8R8:requestedFormat;
    auto device=static_cast<DeviceHandle*>(deviceObject);ImageHandle* texture=nullptr;
    const HRESULT status=backendCreateTexture(device,width,height,levels,usage,nativeFormat,pool,&texture);
    if(FAILED(status)||!texture)return false;
    const uint32_t handle=wrap(texture,Kind::Texture);
    if(nativeFormat!=requestedFormat){
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        setCompressedTexture(objects.at(handle),std::make_shared<CompressedTexture>(requestedFormat,width,height,texture->GetLevelCount(),1));
    }
    write(outTexture,handle);*count=9;*result=D3D_OK;++statAsyncTextureCreates;return true;
}
// The game's device (one): its guest handle and native object, valid while handlesRetiredEpoch is unchanged.
// Preserve the lifted ECX/EDX value without looking up a guest method per mesh.
uint32_t deviceDescriptor=0,deviceSerial=0;
fo2render::CommandContext* commandContext=nullptr;
uint32_t deviceHandle=0;GraphicsObject* deviceNative=nullptr;uint64_t deviceHandleEpoch=~0ull;
// ---- Render target and depth surface queries without waiting (FlatOut 2) ----
// A race frame asks GetRenderTarget ~2x and GetDepthStencilSurface ~1x (its post effects), each a synchronous call
// that waited for the render thread to finish the queued frame (~4.5 ms each). The surfaces bound are known on
// this side: what the game set through the queue, and before that what a first synchronous query returned
// (noteSurfaceQuery). The answer is that guest surface with one more reference, as D3D does. Reset forgets
// them. FO2_ASYNC_TARGETS=0: synchronous as before.
uint32_t knownTarget[4]={};bool targetKnown[4]={};uint32_t knownDepth=0;bool depthKnown=false;
static bool asyncTargetsOn(){static const bool on=[]{const char* e=std::getenv("FO2_ASYNC_TARGETS");return !(e&&e[0]=='0');}();return on;}
// The game Releases what it got at once; its count then fell to zero, the wrapper was retired and the next query
// went synchronous again to make a new one. A surface learnt from a query keeps one reference of the bridge
// (a "hold", with its native AddRef queued like any other) until Reset.
std::vector<uint32_t> heldSurfaces;
// An allocator can reuse a retired guest address for a different surface.
void forgetTarget(uint32_t address) {
    for (unsigned i=0;i<4;++i)
        if (knownTarget[i]==address) targetKnown[i]=false;
    if (knownDepth==address) depthKnown=false;
}
void holdSurface(uint32_t h){
    Object* o=cachedObject(h);if(!o||o->kind!=Kind::Surface)return;
    for(uint32_t held:heldSurfaces)if(held==h)return;
    ++o->references;heldSurfaces.push_back(h);
}
void releaseHeldSurfaces(){
    for(uint32_t h:heldSurfaces){
        auto* o=cachedObject(h);
        if(o && !--o->references)retireQueued(h);
    }
    heldSurfaces.clear();
}
void noteSurfaceQuery(uint32_t method,const uint32_t* args){
    auto at=[](uint32_t address){uint32_t v;std::memcpy(&v,pointer(address),4);return v;};
    if(method==38&&args[1]<4&&args[2]){knownTarget[args[1]]=at(args[2]);targetKnown[args[1]]=true;holdSurface(knownTarget[args[1]]);}
    if(method==40&&args[1]){knownDepth=at(args[1]);depthKnown=true;holdSurface(knownDepth);}
}
// The guest surface h handed out with one more reference; false if it is no longer a live surface.
bool handOutSurface(uint32_t h,uint32_t out){
    Object* o=cachedObject(h);if(!o||o->kind!=Kind::Surface)return false;
    ++o->references;write(out,h);return true;
}
uint32_t streamBind[4][3]={};   // SetStreamSource as the game issued it: buffer handle, offset, stride
// FO2_SPARKS=0: FlatOut 2's particle strips (sparks, dust: 24-byte vertices, triangle strips from a big dynamic
// buffer) are not drawn at all (otherwise the Metal adapter repairs incomplete strips).
// The HUD is drawn the same way from the same buffer but flat on the
// screen (c3, the clip w row, is 0,0,0,1): only perspective draws count, and with c3 unknown here (the
// constant shadow is forgotten at synchronous calls) the draw is left alone.
bool particleStrip(uint32_t type,uint32_t vertices){
    const uint32_t handle=streamBind[0][0],stride=streamBind[0][2];
    if(type!=D3DPT_TRIANGLESTRIP||stride!=24||!handle||vertices<4)return false;
    if(!shadow||!shadow->vscValid[3])return false;
    const float* w=shadow->vsc[3];
    if(std::fabs(w[0])+std::fabs(w[1])+std::fabs(w[2])<1e-6f)return false;
    auto it=bufferShadows.find(handle);
    return it!=bufferShadows.end()&&it->second.dynamic&&it->second.size>=(512u<<10);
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
        if (pendingPass.pass->count==1) ++statPushed;
        return true;
    }
    Cmd c{};c.op=OpStateUpdate;c.context=device;
    c.store(u);
    ++statPushed;push(c);
    return true;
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

// One encoder for lifted state setters, captured effect replay and device
// calls. No guest address or method number crosses the queue in this command.
inline bool queueState(fo2guest::StateMethod spec,uint32_t method,const uint32_t* args,
                       uint32_t* count,fo2render::CommandContext* device) {
    using F=fo2render::StateField;
    *count=spec.words;
    if (materialProbe.device) materialProbe.observe(method,args);
    if (evalProbe.expected.method) {
        ++evalProbe.calls;
        evalProbe.matched=method==evalProbe.expected.method && spec.words<=4 &&
            !std::memcmp(args,evalProbe.expected.args.data(),spec.words*4);
        const auto& bank=evalProbe.bank;
        if (evalProbe.matched && bank.count)
            evalProbe.matched=!std::memcmp(pointer(args[2]),bank.data.data(),bank.count*16);
    }
    if (spec.field==F::VertexFloat || spec.field==F::PixelFloat)
        return args[2] && queueParameters(spec.field==F::VertexFloat,args[1],args[3],pointer(args[2]),device);
    BackendPipelineResource* pipeline=nullptr;
    if ((spec.field==F::VertexProgram || spec.field==F::PixelProgram || spec.field==F::Declaration) && args[1]) {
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
    BackendTexture* texture=nullptr;
    if (spec.field==F::Texture && args[2]) {
        auto* object=cachedObject(args[2]);
        if (!object || !object->texture) return false;
        texture=object->texture;
    }
    BackendGeometry* geometry=nullptr;
    if (spec.field==F::Stream || spec.field==F::Indices) {
        const bool index=spec.field==F::Indices;
        const auto handle=args[index ? 1 : 2];
        if (handle) {
            auto* buffer=cachedObject(handle);
            if (!buffer || buffer->kind!=(index ? Kind::IndexBuffer : Kind::VertexBuffer) ||
                !buffer->geometry) return false;
            geometry=buffer->geometry;
        }
    }
    if (!recordingBlock && spec.field==F::Stream && args[1]<4) {
        auto& stream=streamBind[args[1]];
        stream[0]=args[2];stream[1]=args[3];stream[2]=args[4];
    }
    if (!recordingBlock && filterState(method,args,count)) { ++filtered;return true; }
    if (spec.field==F::Texture || spec.field==F::Sampler || spec.field==F::Raster ||
        spec.field==F::VertexProgram || spec.field==F::PixelProgram)
        prepareMaterialWrites(device);
    fo2render::StateUpdate u{spec.field};
    switch (spec.field) {
    case F::Texture:
        u.slot=args[1];u.resource=texture;
        ++stateStats.texture;break;
    case F::VertexProgram: case F::PixelProgram: u.resource=pipeline;++stateStats.program;break;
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
            knownTarget[0]=args[2];targetKnown[0]=true;
            viewportKnown=surface!=nullptr;
            if (surface)
                viewportShadow={0,0,surface->view->width,surface->view->height,0.f,1.f};
        }
        break;
    case F::DepthTarget:
        u.resource=surface;
        knownDepth=args[1];depthKnown=true;break;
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
        u.data=copyData(pointer(args[1]),spec.field==F::Scissor ? sizeof(fo2render::Scissor) : sizeof(fo2render::SurfaceMaterial));break;
    case F::Transform: case F::MultiplyTransform:
        if (!args[2]) return false;
        u.key=args[1];u.data=copyData(pointer(args[2]),sizeof(fo2render::TransformMatrix));break;
    case F::Declaration: u.resource=pipeline;break;
    case F::VertexFormat: u.value=args[1];break;
    case F::Raster: u.key=args[1];u.value=args[2];break;
    case F::Sampler: case F::TextureStage: u.slot=args[1];u.key=args[2];u.value=args[3];break;
    case F::Stream:
        u.slot=args[1];u.resource=geometry;
        u.key=args[3];u.value=args[4];break;
    case F::StreamRate: u.slot=args[1];u.value=args[2];break;
    case F::Indices: u.resource=geometry;break;
    case F::None: return false;
    }
    if (spec.field!=F::Texture && spec.field!=F::VertexProgram && spec.field!=F::PixelProgram &&
        !(spec.field>=F::VertexFloat && spec.field<=F::PixelBool)) ++stateStats.pipeline;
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
    ++statPushed;push(c);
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
            streamBind[0][0]=0;
            shadow->buffers.streams[0].valid=false;
            if (indexed) shadow->buffers.indexValid=false;
        } else if (!indexed) {
            static const bool sparks=[]{const char* e=std::getenv("FO2_SPARKS");return !(e&&e[0]=='0');}();
            if (!sparks && particleStrip(args[1],range.count)) return true;
        }
        c.op=OpDraw;c.store(fo2render::DrawPacket(range));
    }
    ++statPushed;push(c);return true;
}
// Guest outputs and handle creation cannot be replayed as setters.
void invalidateReplay(){
    if(hudRecording)hudRecordInvalidate();
    if(passMode==2)passConflict=true;
    if(capActive)capBad=true;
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
        if(method==66 && read.slot<8 && read.key<33 && sh.tssValid[read.slot][read.key])
            cached=&sh.tss[read.slot][read.key];
        if(method==68 && read.slot<16 && read.key<16 && sh.ssValid[read.slot][read.key])
            cached=&sh.ss[read.slot][read.key];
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
    if(cached){
        std::memcpy(pointer(out),cached,bytes);
        ++stateStats.cached;
    }else{
        ++stateStats.reads;++statSyncs;
        auto* device=static_cast<DeviceHandle*>(deviceNative);
        BackendBinding binding;
        void* destination=kind==Kind{} ? pointer(out) : &binding;
        submitFunction([&]{*result=backendReadState(device,read,destination);},false);
        if(kind!=Kind{}){
            if(!*result && read.field==F::Stream){
                write(args[3],binding.offset);write(args[4],binding.stride);
            }
            write(out,kind==Kind::Texture ? wrapTexture(static_cast<TextureHandle*>(binding.object))
                                          : wrap(binding.object,kind));
        }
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

// Validate the whole group before changing shadows or publishing any work.
// Declining a partial group must leave the original Begin/End free to run.
uint32_t queueEffectScope(const fo2guest::EffectScope& input) {
    if (!input.count || input.count>input.handles.size()) return 0;
    std::array<fo2render::StateSnapshot*,5> parts{};
    uint32_t last=0;
    for (unsigned i=0;i<input.count;++i) {
        const auto h=input.handles[i];
        auto* block=cachedObject(h);
        if (!block || block->kind!=Kind::StateBlock || !block->references ||
            !block->snapshot || !block->descriptor) return 0;
        uint32_t descriptor;
        std::memcpy(&descriptor,pointer(h),sizeof descriptor);
        if (block->descriptor!=descriptor) return 0;
        parts[i]=block->snapshot;
        last=descriptor;
    }
    Cmd c{};
    c.op=OpStateBlock;
    c.detail=uint16_t(input.restore ? fo2render::BlockAction::Apply : fo2render::BlockAction::Capture);
    c.snapshot=parts[0];
    c.a[1]=input.count-1;
    if (c.a[1]) c.p0=copyData(parts.data()+1,c.a[1]*sizeof parts[0]);
    if (input.restore) forgetShadow();
    for (unsigned i=0;i<input.count;++i) updateBlockViewport(input.handles[i],input.restore);
    push(c);
    if (input.restore) ++stateStats.scopeEnds;
    else ++stateStats.scopeBegins;
    stateStats.scopeParts+=input.count;
    return last;
}
bool queueBlock(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    using A=fo2render::BlockAction;
    using S=fo2render::StateScope;
    if(method==4 || method==5){
        Object* block=cachedObject(args[0]);if(!block||block->kind!=Kind::StateBlock)return false;
        if(method==5)forgetShadow();  // Apply changes device state behind the shadow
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
        auto* block=backendReserveBlock(static_cast<DeviceHandle*>(deviceNative));
        c.snapshot=backendSnapshot(block);
        const auto handle=wrap(block,Kind::StateBlock);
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
    if(hudRecording)hudRecordInvalidate();
    if(passMode==2)passConflict=true;
    if(capActive)capBad=true;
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
            if(*result==D3D_OK&&args[5]){const uint32_t h=*static_cast<const uint32_t*>(pointer(args[5]));if(Object* o=cachedObject(h))plainSurfaces[h]=o->native;}
            return true;}
        return queueSurfaceTransfer(method,args,count,result);
    }
    if(method==34)return queueSurfaceTransfer(method,args,count,result);
    if(asyncTargetsOn()){
        if(method==38&&args[1]<4&&args[2]&&targetKnown[args[1]]){
            const uint32_t h=knownTarget[args[1]];*count=3;
            if(!h){write(args[2],0);*result=D3DERR_NOTFOUND;return true;}
            if(handOutSurface(h,args[2])){*result=D3D_OK;return true;}
            targetKnown[args[1]]=false;return false;
        }
        if(method==40&&args[1]&&depthKnown){
            const uint32_t h=knownDepth;*count=2;
            if(!h){write(args[1],0);*result=D3DERR_NOTFOUND;return true;}
            if(handOutSurface(h,args[1])){*result=D3D_OK;return true;}
            depthKnown=false;return false;
        }
    }
    return false;
}

bool queueTextureCopy(const uint32_t* args,uint32_t* count,uint32_t* result) {
    auto* src=cachedObject(args[1]);
    auto* dst=cachedObject(args[2]);
    if (!src || !dst || !backendCanCopyTexture(src->texture,dst->texture)) return false;
    Cmd c{};c.op=OpTextureCopy;c.obj=src->texture;c.obj2=dst->texture;
    // The following unlock/release commands retire their objects in FIFO order.
    dropSurfaceShadows(args[2]);
    push(c);*count=3;*result=D3D_OK;
    return true;
}

void queuePresent(bool direct) {
    ++(direct ? frameStats.presented : frameStats.oldPresent);
    Cmd c{};c.op=OpPresent;c.context=commandContext;
    static bool noted=false;if(!noted){noted=true;d3d9NoteGameThread();}
    uint64_t frame=presentsQueued.fetch_add(1)+1;push(c,true);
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
        std::fprintf(stderr,"[FO2 EFFECT] begin=%u end=%u parts=%u\n",
                     stateStats.scopeBegins,stateStats.scopeEnds,stateStats.scopeParts);
        std::fprintf(stderr,"[FO2 MATERIAL PASS] packets=%u fields=%u barriers=%u\n",
                     passStats.packets,passStats.fields,passStats.barriers);
        std::fprintf(stderr,"[FO2 EVAL] native=%u original=%u verified=%u mismatch=%u raster=%u sampler=%u texture=%u program=%u constants=%u nested=%u\n",
                     evalStats.native,evalStats.original,evalStats.verified,evalStats.mismatch,
                     evalStats.raster,evalStats.sampler,evalStats.texture,evalStats.program,evalStats.constants,evalStats.nested);
        std::fprintf(stderr,"[FO2 PASS FLOW] lists=%u shaders=%u declined=%u verified=%u mismatch=%u runs=%u entries=%u\n",
                     effectPassStats.lists,effectPassStats.shaders,effectPassStats.declined,
                     effectPassStats.verified,effectPassStats.mismatch,
                     effectPassStats.runs,effectPassStats.entries);
        std::fprintf(stderr,"[FO2 REGISTERS] transforms=%u vector=%u rejected=%u verified=%u mismatch=%u\n",
                     registerStats.transforms,registerStats.vector,registerStats.rejected,
                     registerStats.verified,registerStats.mismatch);
        registerStats={};
        const auto& mr=materialRegisterStats;
        std::fprintf(stderr,"[FO2 MATERIAL REGISTERS] vs=%u ps=%u light=%u tint=%u declined=%u verified=%u mismatch=%u\n",
                     mr.vertex,mr.pixel,mr.lighting,mr.tint,mr.declined,mr.verified,mr.mismatch);
        materialRegisterStats={};
        effectPassStats={};
        evalStats={};
        passStats={};
        stateStats={};
        std::fprintf(stderr,"[FO2 REFS] added=%u released=%u shortcut=%u finalRelease=%u\n",
                     referenceStats.added,referenceStats.released,referenceStats.shortcut,referenceStats.finalRelease);
        referenceStats={};
        std::fprintf(stderr,"[FO2 RESOURCES] buffers=%u textures=%u locks=%u unlocks=%u rects=%u uploads=%u slow=%u openRects=%zu\n",
                     resourceStats.buffers,resourceStats.textures,resourceStats.locks,resourceStats.unlocks,
                     resourceStats.rects,resourceStats.uploads,resourceStats.slow,texLocks.size());
        resourceStats={};
        std::fprintf(stderr,"[FO2 SURFACES] queries=%u levels=%u locks=%u copies=%u targets=%u transfers=%u slow=%u\n",
                     surfaceStats.queries,surfaceStats.levels,surfaceStats.locks,surfaceStats.copies,
                     surfaceStats.targets,surfaceStats.transfers,surfaceStats.slow);
        surfaceStats={};
    }
    if(frame%240==0){static uint64_t f0=0,p0=0,s0=0;
        std::fprintf(stderr,"[D3D9 queue] per frame: queued=%.0f filtered=%.0f sync=%.1f\n",(statPushed-p0)/240.0,(filtered-f0)/240.0,(statSyncs-s0)/240.0);
        f0=filtered;p0=statPushed;s0=statSyncs;
        std::fprintf(stderr," (async buffer creates %llu, releases %llu, texture creates %llu so far)\n",(unsigned long long)statAsyncCreates,(unsigned long long)statAsyncReleases,(unsigned long long)statAsyncTextureCreates);}
    // At most one frame in flight: wait for the previous Present, then reuse its arena.
    // The wait releases the guest machine so the game's other threads (sound) can run meanwhile.
    d3d9BridgeWaitWithoutMachine([&]{nfsEmulatePace();waitDone([&]{return presentsDone.load(std::memory_order_acquire)+1>=frame;},50,0);});
    arenaIndex^=1;arenas[arenaIndex].used=0;
    sceneGroups[arenaIndex].clear();
    if (postGates[arenaIndex].missed() && !postFailed) {
        postFailed=true;
        std::fprintf(stderr,"[FO2 POST] Native HDR did not start, restoring guest postprocessing\n");
    }
    postGates[arenaIndex]={};
}

// Save any return values before this call. The handle and its parent
// may disappear together, with both native releases ordered after draws.
bool queueLastRelease(uint32_t handle,Object& object) {
    if (object.references!=1) return false;
    switch (object.kind) {
    case Kind::StateBlock: blockViewports.erase(handle);break;
    case Kind::Declaration: case Kind::D3D9:break;
    case Kind::Surface: case Kind::Texture: case Kind::Cube:
    case Kind::VertexBuffer: case Kind::IndexBuffer:
        if (!asyncBuffersOn()) return false;
        if (object.kind==Kind::Surface) plainSurfaces.erase(handle);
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
        if(o&&o->kind==Kind::Texture){*count=1;*result=static_cast<ImageHandle*>(o->native)->GetLevelCount();return true;}
    }
    if(kind==2){
        if (!rememberDevice(args[0])) return false;
        if(method==31)return queueTextureCopy(args,count,result);
        if(method==26||method==27)return createBufferAsync(deviceNative,method,args,count,result);
        if(method==23)return createTextureAsync(deviceNative,args,count,result);
        if(method>=59 && method<=61)return queueBlock(method,args,count,result);
        if(readState(method,args,count,result))return true;
        if(method==16){
            for(auto& k:targetKnown)k=false;
            depthKnown=false;
            releaseHeldSurfaces();
        }
        if(method==30 || method==32 || method==34 || method==36 || method==38 || method==40)
            return queueSurfaceDevice(method,args,count,result);
        if(method!=17){
            const bool queued=queueDeviceCall(method,args,count,commandContext);
            // queueState updates the cache only for supported target slots.
            if (!queued && method==37 && args[1]<4) targetKnown[args[1]]=false;
            if (!queued && method==39) depthKnown=false;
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
        *result=querySurfaceObject(kind,method,obj->native,args);
        return true;
    }
    if(kind==5&&(method==13||method==14))return surfaceLockAsync(method,args,count,result);
    if(kind==3&&(method==19||method==20)){dropSurfaceShadows(args[0]);return textureLockAsync(method,args,count,result);}
    if((kind==6||kind==7)&&method==11)return lockBufferAsync(kind,args,count,result);
    if((kind==6||kind==7)&&method==12)return unlockBufferAsync(kind,args,count,result);
    if(kind==11&&(method==4||method==5))return queueBlock(method,args,count,result);
    return false;
}
// ---- HUD at half rate (NFSU2_HUD_HALF, src/runtime/hud_half.c) ----
// While driving, the game's front-end/HUD renderer (sub_005361B0: ~200 quads, ~8% of the game thread)
// runs every other frame. On the frames it runs, every D3D9 call it makes is recorded (method, arguments
// and the bytes they point at; the shadow is forgotten first so no state call is filtered out of the
// recording); on the frames in between the recording is replayed instead. A recording that contains
// anything else (synchronous calls, locks, state blocks) is not replayed, nor one whose objects were released
// since (checked when handlesRetiredEpoch moved): the HUD then simply runs.
bool hudRecording=false;
struct HudCall {uint32_t kind,method,a[9],off[2],len[2],arg[2];};
struct HudRec {std::vector<HudCall> calls;std::vector<uint8_t> blob;std::vector<std::pair<uint32_t,GraphicsObject*>> objs;bool valid=false;uint64_t epoch=0;};
HudRec hudRec;
uint32_t hudScratch=0,hudScratchSize=0;
void hudRecordInvalidate(){hudRec.valid=false;}
void hudRecordBegin(){hudRec.calls.clear();hudRec.blob.clear();hudRec.objs.clear();hudRec.valid=true;hudRec.epoch=handlesRetiredEpoch;forgetShadow();hudRecording=true;}
void hudRecordEnd(){hudRecording=false;}
static void hudData(HudCall& c,int slot,uint32_t argIndex,size_t bytes){
    c.arg[slot]=argIndex;c.len[slot]=0;c.off[slot]=0;
    if(!c.a[argIndex]||!bytes)return;
    if(bytes>(1u<<20)){hudRec.valid=false;return;}
    c.off[slot]=static_cast<uint32_t>(hudRec.blob.size());c.len[slot]=static_cast<uint32_t>(bytes);
    const uint8_t* src=static_cast<const uint8_t*>(pointer(c.a[argIndex]));hudRec.blob.insert(hudRec.blob.end(),src,src+bytes);
}
void hudRecordCall(uint32_t kind,uint32_t method,const uint32_t* args,bool deferred){
    if(!hudRec.valid)return;
    if(!deferred){hudRec.valid=false;return;}
    if(kind!=2){
        if(method==1||method==2)return;                       // AddRef/Release pairs: no device effect
        if((kind==5&&method==12)||((kind==3||kind==4)&&method==17))return;  // descriptions
        hudRec.valid=false;return;
    }
    HudCall c{};c.kind=kind;c.method=method;for(int i=0;i<9;++i)c.a[i]=args[i];c.arg[0]=c.arg[1]=99;
    // Objects the calls refer to: checked at replay instead of handlesRetiredEpoch (which changes whenever the
    // world streams a texture in or out: the HUD then replayed on only ~40% of freeroam frames).
    auto obj=[&](uint32_t h){if(!h)return;Object* o=cachedObject(h);if(!o){hudRec.valid=false;return;}hudRec.objs.push_back({h,o->native});};
    switch(method){case 65:case 100:case 37:obj(args[2]);break;case 87:case 92:case 107:case 104:case 39:obj(args[1]);break;default:break;}
    switch(method){
    case 17:case 3:hudRec.valid=false;return;
    case 43:hudData(c,0,2,size_t(args[1])*sizeof(D3DRECT));break;
    case 44:case 46:hudData(c,0,2,sizeof(D3DMATRIX));break;
    case 47:hudData(c,0,1,sizeof(D3DVIEWPORT9));break;
    case 49:hudData(c,0,1,sizeof(D3DMATERIAL9));break;
    case 51:hudData(c,0,2,sizeof(D3DLIGHT9));break;
    case 55:hudData(c,0,2,16);break;
    case 75:hudData(c,0,1,sizeof(RECT));break;
    case 83:hudData(c,0,3,size_t(vertexCount(static_cast<D3DPRIMITIVETYPE>(args[1]),args[2]))*args[4]);break;
    case 84:hudData(c,0,5,size_t(vertexCount(static_cast<D3DPRIMITIVETYPE>(args[1]),args[4]))*(args[6]==D3DFMT_INDEX16?2:4));
            hudData(c,1,7,size_t(args[2]+args[3])*args[8]);break;
    case 94:case 109:case 96:case 111:hudData(c,0,2,size_t(args[3])*16);break;
    case 98:case 113:hudData(c,0,2,size_t(args[3])*4);break;
    default:break;
    }
    hudRec.calls.push_back(c);
}
// ---- Generic call capture (src/runtime/world_cull.c: per-item fast path learning) ----
// Records every D3D9 call reaching tryDefer between nfsCapBegin and nfsCapEnd, with the bytes pointer
// arguments refer to (shader constants, matrices, user-pointer vertices). A synchronous call makes the
// capture invalid.
struct CapRec {uint32_t kind,method,a[9],off[2],len[2],arg[2];};
bool capActive=false,capBad=false;
std::vector<CapRec> capRecs;std::vector<uint8_t> capBytes;
static void capData(CapRec& c,int slot,uint32_t argIndex,size_t bytes){
    c.arg[slot]=argIndex;c.len[slot]=0;c.off[slot]=0;
    if(!c.a[argIndex]||!bytes)return;
    if(bytes>(1u<<20)){capBad=true;return;}
    c.off[slot]=static_cast<uint32_t>(capBytes.size());c.len[slot]=static_cast<uint32_t>(bytes);
    const uint8_t* src=static_cast<const uint8_t*>(pointer(c.a[argIndex]));capBytes.insert(capBytes.end(),src,src+bytes);
}
static void capRecord(uint32_t kind,uint32_t method,const uint32_t* args,bool ok){
    if(capBad)return;
    if(!ok){capBad=true;return;}
    if(kind!=2){if(method==1||method==2)return;if((kind==5&&method==12)||((kind==3||kind==4)&&method==17))return;capBad=true;return;}
    CapRec c{};c.kind=kind;c.method=method;for(int i=0;i<9;++i)c.a[i]=args[i];c.arg[0]=c.arg[1]=99;
    switch(method){
    case 17:case 3:capBad=true;return;
    case 43:capData(c,0,2,size_t(args[1])*sizeof(D3DRECT));break;
    case 44:case 46:capData(c,0,2,sizeof(D3DMATRIX));break;
    case 47:capData(c,0,1,sizeof(D3DVIEWPORT9));break;
    case 49:capData(c,0,1,sizeof(D3DMATERIAL9));break;
    case 51:capData(c,0,2,sizeof(D3DLIGHT9));break;
    case 55:capData(c,0,2,16);break;
    case 75:capData(c,0,1,sizeof(RECT));break;
    case 83:capData(c,0,3,size_t(vertexCount(static_cast<D3DPRIMITIVETYPE>(args[1]),args[2]))*args[4]);break;
    case 84:capData(c,0,5,size_t(vertexCount(static_cast<D3DPRIMITIVETYPE>(args[1]),args[4]))*(args[6]==D3DFMT_INDEX16?2:4));
            capData(c,1,7,size_t(args[2]+args[3])*args[8]);break;
    case 94:case 109:case 96:case 111:capData(c,0,2,size_t(args[3])*16);break;
    case 98:case 113:capData(c,0,2,size_t(args[3])*4);break;
    default:break;
    }
    capRecs.push_back(c);
}
// ---- Pass state watch (src/runtime/hud_half.c, lazy effect passes) ----
// Mode 1 (during a real BeginPass): remember which device states the pass sets (a 4096-bit set of hashed
// keys: render state, texture stage, sampler, texture stage, shader, each constant register, ...).
// Mode 2 (while an EndPass is deferred): any call that sets one of those states, any synchronous call or
// lock, and Present mark a conflict, so the next BeginPass is a real one. Hash collisions only cause
// extra real BeginPasses.
int passMode=0;bool passConflict=false;uint64_t passKeys[64];
static inline void passMark(uint32_t m,uint32_t a,uint32_t b){
    const uint32_t k=(m*0x9E3779B1u^a*0x85EBCA6Bu^b*0xC2B2AE35u)>>20;
    if(passMode==1)passKeys[k>>6]|=1ull<<(k&63);
    else if(passKeys[k>>6]&(1ull<<(k&63)))passConflict=true;
}
void passNote(uint32_t kind,uint32_t method,const uint32_t* args,bool ok){
    if(kind!=2){
        if(method==1||method==2)return;
        if((kind==5&&method==12)||((kind==3||kind==4)&&method==17))return;
        if(passMode==2)passConflict=true;
        return;
    }
    if(!ok){if(passMode==2)passConflict=true;return;}
    switch(method){
    case 81:case 82:case 83:case 84:case 43:return;                 // draws, Clear
    case 17:case 3:if(passMode==2)passConflict=true;return;          // Present
    case 94:case 109:case 96:case 111:case 98:case 113:
        for(uint32_t r=0;r<args[3]&&r<256;++r)passMark(method,args[1]+r,0);return;
    case 57:case 65:case 44:case 46:passMark(method,args[1],0);return;
    case 67:case 69:passMark(method,args[1],args[2]);return;
    case 87:case 89:passMark(87,0,0);return;                         // declaration / FVF
    default:passMark(method,0,0);return;
    }
}
bool tryDefer(uint32_t kind,uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    const bool ok=tryDeferImpl(kind,method,args,count,result);
    if (ok) fo2guest::inventory::record(fo2guest::inventory::Route::deferred,kind,method);
    if(passMode)passNote(kind,method,args,ok);
    if(hudRecording)hudRecordCall(kind,method,args,ok);
    if(capActive)capRecord(kind,method,args,ok);
    return ok;
}
bool hudReplay(){
    if(!hudRec.valid||hudRec.calls.empty())return false;
    const uint64_t curEpoch=handlesRetiredEpoch.load(std::memory_order_acquire);
    if(hudRec.epoch!=curEpoch){
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        for(const auto& o:hudRec.objs){auto f=objects.find(o.first);if(f==objects.end()||f->second.native!=o.second)return false;}
        hudRec.epoch=curEpoch;  // all still alive: no need to check again until the next change
    }
    if(hudRec.blob.size()>hudScratchSize){
        if(hudScratch)freeGuest(hudScratch);
        hudScratchSize=static_cast<uint32_t>(hudRec.blob.size()*2+4096);hudScratch=allocateGuest(hudScratchSize);
        if(!hudScratch){hudScratchSize=0;return false;}
    }
    if(!hudRec.blob.empty())std::memcpy(pointer(hudScratch),hudRec.blob.data(),hudRec.blob.size());
    forgetShadow();
    for(const HudCall& c:hudRec.calls){
        uint32_t a[12]={};for(int i=0;i<9;++i)a[i]=c.a[i];
        for(int k=0;k<2;++k)if(c.arg[k]<9&&c.len[k])a[c.arg[k]]=hudScratch+c.off[k];
        uint32_t count=0,result=0;
        if (tryDeferImpl(c.kind,c.method,a,&count,&result))
            fo2guest::inventory::record(fo2guest::inventory::Route::hud,c.kind,c.method);
    }
    return true;
}
}  // namespace rt
// Native D3DX effect engine (src/runtime/fx_cache.c): a device method call (args[0] = the device handle),
// queued or filtered without the guest COM dispatch layers. 0 = must take the regular (synchronous) path.
extern "C" int nfsD3dDeviceCall(uint32_t method,const uint32_t* args,uint32_t* result){
    if(!rt::enabled)return 0;
    uint32_t a[12]={};std::memcpy(a,args,4*sizeof(uint32_t));uint32_t count=0;
    return rt::tryDefer(2,method,a,&count,result)?1:0;
}
// Pass state watch (hud_half.c): 1 record the states a BeginPass sets, 2 watch them, 0 off.
// 3: watch again after a pause, keeping a conflict already seen.
extern "C" void nfsPassWatch(int mode){
    if(mode==1){std::memset(rt::passKeys,0,sizeof rt::passKeys);}
    if(mode==2)rt::passConflict=false;
    if(mode==3)mode=2;
    rt::passMode=rt::enabled?mode:0;
}
extern "C" int nfsPassConflict(){return rt::passConflict||!rt::enabled?1:0;}
// Device calls queued so far (world_cull.c: commit-run verification).
extern "C" uint64_t nfsD3dPushedCount(){return rt::statPushed;}
extern "C" void nfsCapBegin(){rt::capRecs.clear();rt::capBytes.clear();rt::capBad=false;rt::capActive=rt::enabled;}
extern "C" int nfsCapEnd(){rt::capActive=false;return rt::capBad||!rt::enabled?-1:static_cast<int>(rt::capRecs.size());}
extern "C" const void* nfsCapRecs(){return rt::capRecs.data();}
extern "C" const uint8_t* nfsCapBytes(){return rt::capBytes.data();}
extern "C" uint32_t nfsCapBytesSize(){return static_cast<uint32_t>(rt::capBytes.size());}
// Any deferrable call by kind/method (args[0] = the object handle); 0 = not deferrable here.
// ---- Shortcuts for device calls from the lifted code ----
// Every D3D9 call from the game took the generic path: the arguments copied off the guest stack, the method decoded
// from the call address, the recording hooks checked one by one, the call dispatched by kind and method. The call-site
// cache (arm64_guest.h) keeps one handler per method address, so guest_runtime.cpp gives each device method its own
// handler, which passes the guest stack straight here. The recording hooks run as tryDefer runs them (pass watch, HUD
// recording, capture, in that order, for deferred calls); a device handle not seen yet goes the generic way.
// NFSU2_D3D_SHORTCUTS=0: generic path only.
extern "C" int nfsD3dShortcutsEnabled(){static const bool on=[]{const char* e=std::getenv("NFSU2_D3D_SHORTCUTS");return !(e&&e[0]=='0');}();return on;}
// AddRef/Release of textures and buffers (D3DX changes a texture's count every time an effect sets it: ~1500 calls
// a frame). Last releases transfer the native owner to the shared FIFO.
// A zero result declines without changing ownership. Preserve both the
// lifted table register (high word) and the guest reference count (EAX).
uint64_t fo2ResourceRef(uint32_t handle,bool release) {
    using namespace rt;
    if (!enabled || passMode || hudRecording || capActive) return 0;
    auto* o=cachedObject(handle);
    if (!o || !o->descriptor || !o->references) return 0;
    const bool surface=o->kind==Kind::Surface;
    switch (o->kind) {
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
    if(passMode)passNote(kind,method,args,true);
    if(hudRecording)hudRecordCall(kind,method,args,true);
    if(capActive)capRecord(kind,method,args,true);
    return 1;
}
// One instanced draw for consecutive replayed world items with the same mesh (src/runtime/world_cull.c replayGroup):
// dip = the DrawIndexedPrimitive arguments after the device, registers = the vertex-shader registers that follow the
// world matrix, data = instances x registers vec4. The filter's shadow ends with the last instance's values, as the
// device's register file does. 0 = not queued (render thread off, or something is being recorded): draw them singly.
extern "C" int nfsD3dDrawInstanced(const uint32_t* dip,uint32_t registerCount,const uint16_t* registers,uint32_t instances,const float* data){
    using namespace rt;
    // Preserve each instance's world-pointer provenance and current geometry.
    if(fo2_rt_scene_enabled)return 0;
    static const bool off=[]{const char* e=std::getenv("NFSU2_INSTANCING");return e&&e[0]=='0';}();
    if(off||recordingBlock||!enabled||!shadow||!deviceNative||passMode||hudRecording||capActive||!registerCount||registerCount>16||instances<2||instances>64)return 0;
    const size_t dataBytes=size_t(instances)*registerCount*16,payloadBytes=instanceDataOffset(registerCount)+dataBytes;
    std::vector<uint8_t>& payload=instancePayload;payload.assign(payloadBytes,0);
    std::memcpy(payload.data(),registers,size_t(registerCount)*2);
    std::memcpy(payload.data()+instanceDataOffset(registerCount),data,dataBytes);
    Cmd c{};c.op=OpInstancedDraw;c.context=commandContext;
    fo2render::DrawRange range;
    if (!fo2guest::drawRange(dip[0],dip[4],dip[5],int32_t(dip[1]),true,range)) return 0;
    static_assert(sizeof range<=8*sizeof(uint32_t));
    c.store(range);c.detail=registerCount;c.a[8]=instances;c.p0=copyData(payload.data(),payloadBytes);
    for(uint32_t j=0;j<registerCount;++j){
        const uint32_t reg=registers[j];if(reg>=256)continue;
        std::memcpy(shadow->vsc[reg],data+(size_t(instances-1)*registerCount+j)*4,16);shadow->vscValid[reg]=true;
    }
    ++statPushed;push(c);return 1;
}
extern "C" int nfsD3dDeviceCallShortcut(uint32_t method,const uint32_t* args,uint32_t* count){
    using namespace rt;
    if(!enabled||!shadow)return 0;
    if(args[0]!=deviceHandle||deviceHandleEpoch!=handlesRetiredEpoch.load(std::memory_order_acquire))return 0;
    if(method==17||method==23||method==26||method==27)return 0;   // Present and the creations: generic path
    if(!queueDeviceCall(method,args,count,commandContext))return 0;
    fo2guest::inventory::record(fo2guest::inventory::Route::shortcut,2,method);
    if(passMode)passNote(2,method,args,true);
    if(hudRecording)hudRecordCall(2,method,args,true);
    if(capActive)capRecord(2,method,args,true);
    return 1;
}
extern "C" int nfsD3dCall(uint32_t kind,uint32_t method,const uint32_t* args){
    if(!rt::enabled)return 0;
    uint32_t a[12]={};std::memcpy(a,args,9*sizeof(uint32_t));uint32_t count=0,result=0;
    return rt::tryDefer(kind,method,a,&count,&result)?1:0;
}
extern "C" void nfsHudRecordBegin(){if(rt::enabled)rt::hudRecordBegin();}
extern "C" void nfsHudRecordEnd(){rt::hudRecordEnd();}
extern "C" int nfsHudReplay(){return rt::enabled&&rt::hudReplay()?1:0;}
#endif
