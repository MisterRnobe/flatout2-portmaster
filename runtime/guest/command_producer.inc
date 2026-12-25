// Guest-side ABI translation and FIFO publication. Asynchronous draws,
// transfers, state changes and presentation use native commands. Guest
// pointers are resolved or copied before submission. Synchronous queries wait
// for earlier writes before reading shared storage.
// The guest may build one frame ahead.
#if defined(NFS_R36S)
#include "../render/command_consumer.h"
#include "group_execution.h"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <exception>
#include <functional>
#include <pthread.h>
#include "../host/thread_stats.h"

namespace rt {
using namespace fo2render::fifo;

// Ring of queued calls (FO2_QUEUE_BITS, default 16: 65536 calls). A ring small enough for the L2 (12 bits)
// was measured in Alien Shooter 2: the cache misses on the stores went, but the game thread then waited on a
// full ring (sched_yield) for more than it saved.
const uint32_t queueSize=[]{const char* e=std::getenv("FO2_QUEUE_BITS");int b=e?std::atoi(e):16;return 1u<<(b<10?10:b>16?16:b);}();
// Only the producer sees the registry. The worker shares ring cursors,
// completion fences and the decoder with it.
Consumer consumer(queueSize,std::getenv("FO2_AUDIT_LOOPS")!=nullptr);
auto& queue=consumer.queue;
auto& head=consumer.head;
auto& tail=consumer.tail;
auto& running=consumer.running;
auto& sleeping=consumer.sleeping;
auto& wakeMutex=consumer.wakeMutex;
auto& wakeCv=consumer.wakeCv;
auto& doneMutex=consumer.doneMutex;
auto& doneCv=consumer.doneCv;
auto& presentsDone=consumer.presentsDone;
auto& decodePool=consumer.decodePool;
std::atomic<uint64_t> presentsQueued{0};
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
std::deque<SceneGroup> sceneGroups[2];
std::vector<fo2scene::Snapshot> uploadPins[2];
std::vector<std::shared_ptr<BackendTexture>> texturePins[2];
fo2scene::PostGate postGates[2];
fo2guest::PassAudit passAudit;
fo2guest::FrameMemory frameMemory;
const bool auditPasses=consumer.auditPasses;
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
fo2render::Viewport viewportShadow{};
bool viewportKnown=false;
fo2render::Scissor scissorShadow{};
bool scissorKnown=false,scissorEnabledKnown=false,scissorEnabled=false;
fo2render::RasterPassCache meshPasses;
unsigned meshQueries=0;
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
struct BlockViewport {bool has=false,known=false;fo2render::Viewport value{};};
std::unordered_map<uint32_t,BlockViewport> blockViewports;
bool recordingBlock=false;BlockViewport recorded;


void drain();
void* allocateData(size_t bytes){
    Arena& a=arenas[arenaIndex];
    if(a.buf.empty())a.buf.resize(8u<<20);  // never used: nothing points into it yet
    if(bytes>std::numeric_limits<size_t>::max()/2 || a.used>std::numeric_limits<size_t>::max()-15)
        throw std::runtime_error("Graphics command arena allocation overflow");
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
#include "group_packets.inc"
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
    if (groupScope) groupBarrier();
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
    retireGuestObject(handle,[](std::shared_ptr<void> storage){
        // The frame arena keeps this owner until the FIFO reaches the
        // release after all prior draws and uploads.
        using Owner=std::shared_ptr<void>;
        Cmd c{};
        c.op=OpRelease;
        c.obj=new(allocateData(sizeof(Owner))) Owner(std::move(storage));
        c.retire=[](void* owner){static_cast<Owner*>(owner)->~Owner();};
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
    { FO2_PIPE_SCOPE(Sync); waitDone([&]{return tail.load(std::memory_order_acquire)==target;},1); }
    reclaimMips();
    // Long loading sequences can drain the arena without presenting.
    materialPages[arenaIndex].reset();
    groupPages[arenaIndex].reset();
    singlePages[arenaIndex].reset();
    materialScope.reset(arenaIndex);
}
uint64_t statSyncs=0;
struct BindingStats { unsigned vertices=0,indices=0,elided=0; };
BindingStats bindingStats;
struct StateStats { unsigned matrices=0,viewports=0,materials=0,raster=0,stageResets=0,samplers=0,direct=0,noTable=0,noSlot=0,tableHits=0,tableMisses=0,otherHandles=0,texture=0,constants=0,program=0,pipeline=0,legacy=0,blocks=0,directBlocks=0,cached=0,reads=0; };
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
    { FO2_PIPE_SCOPE(Sync); waitDone([&]{return slot.done.load(std::memory_order_acquire);}); }
    if(slot.error)std::rethrow_exception(slot.error);
}

void runOnRenderThread(std::function<void()> fn){submitFunction(std::move(fn),true);}

void start(){
    if(running.load())return;
    queue=new Cmd[queueSize];
    running=true;
    try {
        worker=std::thread([] {
            consumer.run([](const char* message) {
                static bool reported=false;
                if (!reported) {
                    reported=true;
                    NFS_RUNTIME_LOG(ANDROID_LOG_ERROR,"NFSU2","Rendering failed, stopping guest: %s",message);
                }
                requestGuestRuntimeStop();
            });
        });
    } catch (...) {
        running=false;
        delete[] queue;
        queue=nullptr;
        throw;
    }
    enabled=true;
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
    fo2host::clearGameThread();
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
// buffers, which kept evicting each other in the former 256. Plain statics (not per thread: 48 KB each): graphics calls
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
bool mapGeometry(uint32_t handle,Object& object,uint32_t offset,uint32_t bytes,uint32_t output,
                 uint32_t flags,uint32_t* result) {
    auto* o=&object;
    if((flags&keys::lock::READONLY)&&(flags&keys::lock::DISCARD)){
        *result=keys::status::INVALIDCALL;return true;
    }
    if (!o->geometry || o->staging.guest) return false;
    auto it=bufferShadows.find(handle);
    if(it==bufferShadows.end()){
        const auto size=o->geometry->size;
        BufferShadow sh;sh.size=size;sh.dynamic=o->geometry->dynamic && size && size<=(4u<<20);
        if(sh.dynamic){
            sh.guest=allocateGuest(size);if(!sh.guest)return false;
            readBufferShadow(o->geometry,pointer(sh.guest),size);
            sh.written.include(0,size);
        }
        it=bufferShadows.emplace(handle,sh).first;
    }
    BufferShadow& sh=it->second;
    if (sh.locked) {  *result=keys::status::INVALIDCALL; return true; }
    // FO2_VB_LOCK_LOG=1: gdb's breakpoint fo2_lock_mark on one lock in 16 of the big dynamic vertex buffers (`bt` names the lifted callers).
    static const bool logLocks=std::getenv("FO2_VB_LOCK_LOG")!=nullptr;
    if(logLocks&&object.kind==Kind::VertexBuffer&&sh.size>=(512u<<10)){static uint32_t calls=0;if(bytes>96&&(++calls&15)==0)fo2_lock_mark(bytes);}
    if(!sh.dynamic){
        // Static buffers (world geometry streamed in while driving): the first lock of a new buffer fills
        // it, so it needs no previous contents. Lock hands out a zeroed temporary; Unlock queues the bytes.
        // Later locks (the contents then matter) stay synchronous. ~5 synchronous calls per frame before.
        static const bool off=[]{const char* e=std::getenv("NFSU2_ASYNC_STATIC_BUFFERS");return e&&e[0]=='0';}();
        uint32_t size=bytes;
        // FlatOut 2 locks some static buffers again every race frame (~1.2 lock/unlock pairs a frame): at its
        // second lock a buffer gets the dynamic buffers' permanent guest copy (read once here), so this one and
        // the next locks no longer wait. FO2_ASYNC_RELOCKS=0: those locks stay synchronous.
        static const bool relocks=[]{const char* e=std::getenv("FO2_ASYNC_RELOCKS");return !(e&&e[0]=='0');}();
        if(!off&&relocks&&sh.touched&&!sh.locked&&!sh.temp&&sh.size&&sh.size<=(4u<<20)&&output){
            sh.guest=allocateGuest(sh.size);
            if(sh.guest){
                readBufferShadow(o->geometry,pointer(sh.guest),sh.size);
                sh.written.include(0,sh.size);
                sh.dynamic=true;
                return mapGeometry(handle,object,offset,bytes,output,flags,result);
            }
        }
        if(off||sh.touched||sh.locked||!output||(flags&keys::lock::READONLY)||!sh.size||offset>sh.size)return false;
        if(!size)size=sh.size-offset;
        if(size>sh.size-offset||size>(8u<<20))return false;
        sh.touched=true;
        const uint32_t temp=allocateGuest(size);if(!temp)return false;
        std::memset(pointer(temp),0,size);
        sh.temp=temp;sh.offset=offset;sh.lockSize=size;sh.flags=flags;sh.locked=true;
        write(output,temp);*result=0;return true;
    }

    if(sh.locked||!output){*result=keys::status::INVALIDCALL;return true;}
    uint32_t size=bytes;
    if(offset>sh.size||(size&&size>sh.size-offset)){*result=keys::status::INVALIDCALL;return true;}
    if(!size)size=sh.size-offset;
    if (!sh.guest) {
        sh.guest=allocateGuest(sh.size);
        if (!sh.guest) {
            // Ordered staging will own this lock/unlock pair. A subsequent
            // lock must read back the resulting revision.
            bufferShadows.erase(it);
            return false;
        }
        if (sh.touched && !(flags&keys::lock::DISCARD)) {
            readBufferShadow(o->geometry,pointer(sh.guest),sh.size);
            sh.written.include(0,sh.size);
        } else std::memset(pointer(sh.guest),0,sh.size);
    }
    // DISCARD invalidates the whole vertex/index buffer, not just the lock
    // interval. Otherwise the permanent guest mirror re-uploads stale slots.
    if(flags&keys::lock::DISCARD) {
        const auto cleared=sh.written.discard(pointer(sh.guest));
        if (auto* s=fo2render::geometryMetrics()) s->guestZero+=cleared;
    }
    sh.written.include(offset,size);
    sh.offset=offset;sh.lockSize=size;sh.flags=flags;sh.locked=true;
    write(output,sh.guest+offset);*result=0;return true;
}

void queueBufferUpload(BackendGeometry* geometry,const BufferShadow& sh,const void* source,fo2scene::Snapshot pin={}){
    if (!geometry) throw std::runtime_error("Missing native geometry on unlock");
    Cmd c{};
    c.op=OpBufferUpdate;
    // OpRelease for this wrapper always follows its pending uploads.
    c.obj=geometry;
    c.a[0]=sh.offset;c.a[1]=sh.lockSize;c.detail=(sh.flags&keys::lock::DISCARD)!=0;
    if (pin) {
        c.p0=pin->bytes.data();
        uploadPins[arenaIndex].push_back(std::move(pin));
    } else {
        c.p0=copyData(source,sh.lockSize);
        if (auto* s=fo2render::geometryMetrics()) s->arena+=sh.lockSize;
    }
    if (appendGroup(groupScope.context(),fo2render::GroupUpload{geometry,c.p0,sh.offset,sh.lockSize,c.detail!=0})) {
        ++groupStats.uploads;
        return;
    }
    push(c);
}
bool unmapGeometry(uint32_t handle,uint32_t* result) {
    auto it=bufferShadows.find(handle);if(it==bufferShadows.end())return false;
    BufferShadow& sh=it->second;
    if(!sh.dynamic){
        if(!sh.temp||!sh.locked)return false;
        sh.locked=false;*result=0;
        Object* o=cachedObject(handle);
        if(o) {
            auto* src=pointer(sh.temp);
            auto pin=trackGeometry(handle,o->geometry,sh.offset,src,sh.lockSize,sh.flags&keys::lock::DISCARD);
            queueBufferUpload(o->geometry,sh,src,std::move(pin));
        }
        freeGuest(sh.temp);sh.temp=0;return true;
    }

    if(!sh.locked){*result=keys::status::INVALIDCALL;return true;}
    sh.locked=false;*result=0;
    if((sh.flags&keys::lock::READONLY)||(!sh.lockSize && !(sh.flags&keys::lock::DISCARD)))return true;
    Object* o=cachedObject(handle);if(!o)return true;
    if (fo2scene::tracking()) fo2scene::resources.upload(handle,o->kind==Kind::IndexBuffer,sh.size,sh.offset,
        pointer(sh.guest+sh.offset),sh.lockSize,sh.flags&keys::lock::DISCARD,true);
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
    if(off || (rect && (flags&keys::lock::DISCARD)) || (flags&keys::lock::READONLY) || texLocks.count(key))return false;
    const bool preserve=rect || (!fresh && !(flags&keys::lock::DISCARD));
    // Repeated plain writes need the previous pixels. Keep aliased views
    // and compressed shadows on their ordered mapping path.
    if (preserve && (o->children || o->compressed.texture)) return false;
    TexLock L;CompressedTexture* ct=o->compressed.texture.get();
    if(ct){if(level>=ct->levels||ct->faces!=1)return false;L.pitch=ct->pitch(level);L.rows=(ct->mipHeight(level)+3)/4;L.rowBytes=L.pitch;}
    else{
        input::SurfaceRecord d{};if(input::failed(backendDescribe({o->pixels.storage,0,level},&d)))return false;
        if(d.Pool==keys::pool::DEFAULT||(d.Usage&(keys::usage::RENDERTARGET|keys::usage::DEPTHSTENCIL)))return false;
        try{L.rowBytes=rowBytes(d.Format,d.Width);}catch(...){return false;}
        L.rows=blockCompressed(d.Format)?(d.Height+3)/4:d.Height;L.pitch=(L.rowBytes+3)&~3u;
        if (preserve && L.pitch!=L.rowBytes) return false;
        if (rect) {
            const auto& r=*static_cast<const input::Region*>(pointer(rect));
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
bool mapSurfaceShadow(uint32_t handle,bool unlock,uint32_t out,uint32_t rect,uint32_t flags){
    static const bool on=[]{const char* e=std::getenv("FO2_ASYNC_SURFACE_LOCKS");return !(e&&e[0]=='0');}();
    if(!on)return false;
    Object* self=cachedObject(handle);
    auto found=surfaceShadows.find(handle);
    // the handle now names another object: the copy is not its pixels
    if(found!=surfaceShadows.end()&&!surfaceShadowMatches(found->second,self)){
        freeGuest(found->second.guest);surfaceShadows.erase(found);found=surfaceShadows.end();
    }
    if(unlock){  // UnlockRect
        if(found==surfaceShadows.end()||!found->second.locked)return false;
        SurfaceShadow& s=found->second;s.locked=false;
        if(!(s.flags&keys::lock::READONLY)&&s.native){
            Cmd c{};c.op=OpSurfaceUpload;
            c.a[1]=s.pitch*s.rows;c.a[2]=s.pitch;c.a[3]=s.rows;c.a[4]=s.rowBytes;
            c.p0=copyData(pointer(s.guest),c.a[1]);
            pushUpload(c,std::make_unique<fo2render::PixelTarget>(s.pixels));
        }
        if(s.stale){freeGuest(s.guest);surfaceShadows.erase(found);}
        return true;
    }
    if(!out)return false;
    if(found==surfaceShadows.end()){
        Object* o=self;if(!o||o->kind!=Kind::Surface||!o->parent||o->compressed.texture)return false;
        Object* parent=cachedObject(o->parent);if(!parent||parent->compressed.texture)return false;
        input::SurfaceRecord d{};if(input::failed(backendDescribe(o->pixels,&d))||d.Usage||blockCompressed(d.Format))return false;
        SurfaceShadow s;
        try{s.rowBytes=rowBytes(d.Format,d.Width);}catch(...){return false;}
        s.bpp=s.rowBytes/d.Width;s.pitch=(s.rowBytes+3)&~3u;s.rows=d.Height;
        const size_t bytes=size_t(s.pitch)*s.rows;if(!bytes||bytes>(256u<<10))return false;
        s.guest=allocateGuest(uint32_t(bytes));if(!s.guest)return false;
        uint8_t* dst=static_cast<uint8_t*>(pointer(s.guest));bool ok=false;
        s.pixels=o->pixels;
        runOnRenderThread([&]{ok=s.pixels.read(dst,bytes,s.pitch);});
        if(!ok){freeGuest(s.guest);return false;}
        s.native=o->identity();s.parent=o->parent;s.serial=o->serial;found=surfaceShadows.emplace(handle,s).first;
    }
    SurfaceShadow& s=found->second;if(s.locked)return false;
    uint32_t offset=0;
    if(rect){
        const input::Region* r=static_cast<const input::Region*>(pointer(rect));
        if(r->left<0 || r->top<0 || r->right<=r->left || r->bottom<=r->top ||
           uint32_t(r->right)>s.rowBytes/s.bpp || uint32_t(r->bottom)>s.rows)return false;
        offset=uint32_t(r->top)*s.pitch+uint32_t(r->left)*s.bpp;
    }
    s.locked=true;s.flags=flags;
    write(out,s.pitch);write(out+4,s.guest+offset);return true;
}
// Guest thread: queue a deferrable call, or return false (the caller then runs it synchronously).
// ---- Vertex/index buffers created and released without waiting for the render thread ----
// Creating the CPU-side buffer object on the guest thread avoids draining the queue.
// The backend defers GPU allocation to first use. A final Release retires the guest wrapper
// and queues native destruction behind pending users. NFSU2_ASYNC_BUFFERS=0 uses synchronous calls.
uint64_t statAsyncCreates=0,statAsyncReleases=0;
static bool asyncBuffersOn(){static const bool on=[]{const char* e=std::getenv("NFSU2_ASYNC_BUFFERS");return !(e&&e[0]=='0');}();return on;}
// A newly allocated dynamic buffer starts zeroed. Delay the guest
// mirror until a caller actually asks for a mapped pointer.
void rememberFreshBuffer(uint32_t handle,uint32_t bytes,bool dynamic) {
    if (dynamic && bytes<=(4u<<20)) {
        auto& sh=bufferShadows[handle];
        sh.size=bytes;
        sh.dynamic=true;
    }
}
// ---- Textures created without waiting for the render thread ----
// Create the CPU-side texture object without draining the render queue. Render targets and depth
// textures use synchronous creation. NFSU2_ASYNC_TEXTURES=0 disables deferred creation.
uint64_t statAsyncTextureCreates=0;
// The named loader brackets one CreateTexture with open/finish on the guest thread.

static bool asyncTexturesOn(){static const bool on=[]{const char* e=std::getenv("NFSU2_ASYNC_TEXTURES");return !(e&&e[0]=='0');}();return on;}
uint32_t allocateUploadImage(fo2render::CommandContext* device,const ImageRequest& request,bool pendingBlockChain=false){
    const auto& [width,height,levels,faces,usage,requestedFormat,pool,opaque]=request;
    if (!asyncTexturesOn() || faces!=1 || !width || !height ||
        (usage&(keys::usage::RENDERTARGET|keys::usage::DEPTHSTENCIL))) return 0;
    // This path decodes DXT uploads on the CPU and uses an RGBA texture.
    const uint32_t nativeFormat=compressedFormat(requestedFormat)?keys::format::A8B8G8R8:requestedFormat;
    static const bool eager=std::getenv("FO2_EAGER_TEXTURES")!=nullptr;
    const auto init=eager || nativeFormat==requestedFormat ? TextureInit::Full :
                    pendingBlockChain ? TextureInit::BlockChain : TextureInit::DecodedDXT;
    auto texture=backendAllocateTexture(device,width,height,levels,1,usage,nativeFormat,pool,init);
    const uint32_t handle=publishTexture(texture,opaque);
    if (!handle) return 0;
    if(nativeFormat!=requestedFormat){
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        setCompressedTexture(objects.at(handle),std::make_shared<CompressedTexture>(requestedFormat,width,height,backendImage(texture.get())->levels,1));
    }
    ++statAsyncTextureCreates;
    return handle;
}

// The game's device (one): its guest handle and native object, valid while handlesRetiredEpoch is unchanged.
// Preserve the lifted ECX/EDX value without looking up a guest method per mesh.
uint32_t deviceDescriptor=0;
uint64_t deviceSerial=0;
fo2render::CommandContext* commandContext=nullptr;
uint32_t deviceHandle=0;uint64_t deviceHandleEpoch=~0ull;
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
    (depth ? depthBinding : colorBinding)={pinStorage(entry ? entry->surface : nullptr),true};
}
// FO2_SPARKS=0: FlatOut 2's particle strips (sparks, dust: 24-byte vertices, triangle strips from a big dynamic
// buffer) are not drawn at all (otherwise the Metal adapter repairs incomplete strips).
// The HUD is drawn the same way from the same buffer but flat on the
// screen (c3, the clip w row, is 0,0,0,1): only perspective draws count, and with c3 unknown here (the
// constant shadow is forgotten at synchronous calls) the draw is left alone.
bool particleStrip(uint32_t type,uint32_t vertices){
    if(!shadow || !shadow->vscValid[3] || type!=keys::primitive::TRIANGLESTRIP || vertices<4) return false;
    const auto& stream=shadow->buffers.streams[0];
    if (stream.stride!=24 || !stream.storage) return false;
    const float* w=shadow->vsc[3];
    if(std::fabs(w[0])+std::fabs(w[1])+std::fabs(w[2])<1e-6f)return false;
    return stream.storage->dynamic && stream.storage->size>=(512u<<10) && stream.storage->size<=(4u<<20);
}
// Only the guest boundary depends on these binary layouts.
static_assert(sizeof(fo2render::Viewport)==24 && sizeof(fo2render::Scissor)==16);
static_assert(sizeof(fo2render::TransformMatrix)==64 && sizeof(fo2render::SurfaceMaterial)==68);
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
    if (groupScope) groupBarrier();
    if (!colorBinding.known || !depthBinding.known || !viewportKnown ||
        !scissorKnown || !scissorEnabledKnown) {
        auto* device=commandContext;
        SavedTargets targets;
        fo2render::RasterPass initial;
        submitFunction([&]{
            initial=backendRasterPass(commandContext);
            targets={backendAttachment(device,false),backendAttachment(device,true)};
        },false);
        if (!colorBinding.known) colorBinding={std::move(targets.color),true};
        if (!depthBinding.known) depthBinding={std::move(targets.depth),true};
        if (!viewportKnown) viewportShadow=initial.viewport;
        if (!scissorKnown) scissorShadow=initial.scissor;
        if (!scissorEnabledKnown) scissorEnabled=initial.scissorOn;
        viewportKnown=scissorKnown=scissorEnabledKnown=true;
        if (auditPasses) ++meshQueries;
    }
    fo2render::RasterPass pass;
    if (colorBinding.storage) pass.color=colorBinding.storage->view;
    if (depthBinding.storage) pass.depth=depthBinding.storage->view;
    pass.viewport=viewportShadow;
    pass.scissor=scissorShadow;
    pass.scissorOn=scissorEnabled;
    return meshPasses.capture(pass,uploadSequence);
}

bool saveTargets() {
    if (!colorBinding.known || !depthBinding.known) {
        // Startup and reset have no producer mirror yet. Read both bindings
        // after earlier FIFO commands without publishing guest surfaces.
        auto* device=commandContext;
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
        materialScope.write(u,pinStorage(static_cast<BackendTexture*>(u.resource)));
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

inline bool queueTransform(fo2render::CommandContext* device,uint32_t key,
                           const fo2render::TransformMatrix& matrix,bool multiply=false) {
    using F=fo2render::StateField;
    ++stateStats.pipeline;
    return publishState({multiply ? F::MultiplyTransform : F::Transform,0,key,0,nullptr,
                         copyData(&matrix,sizeof matrix)},device);
}

inline bool queueViewport(fo2render::CommandContext* device,const fo2render::Viewport& view) {
    if (recordingBlock) recorded={true,true,view};
    else { viewportShadow=view;viewportKnown=true; }
    ++stateStats.pipeline;
    return publishState({fo2render::StateField::Viewport,0,0,0,nullptr,copyData(&view,sizeof view)},device);
}

inline bool queueSurfaceMaterial(fo2render::CommandContext* device,const fo2render::SurfaceMaterial& material) {
    ++stateStats.pipeline;
    return publishState({fo2render::StateField::Material,0,0,0,nullptr,copyData(&material,sizeof material)},device);
}

inline bool queueState(fo2guest::StateMethod spec,uint32_t method,const uint32_t* args,
                       uint32_t* count,fo2render::CommandContext* device) {
    using F=fo2render::StateField;
    *count=spec.words;
    if (spec.field==F::VertexFloat || spec.field==F::PixelFloat)
        return args[2] && queueParameters(spec.field==F::VertexFloat,args[1],args[3],pointer(args[2]),device);
#ifdef FO2_D3DX_LIFTED
    if (spec.field==F::Texture) return submitBinding({F::Texture,args[1]},args[2],device,true);
    if (spec.field==F::Sampler) return submitBinding({F::Sampler,args[1],args[2],args[3]},0,device,true);
#endif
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
            rememberColorTarget(pinStorage(surface));
        }
        break;
    case F::DepthTarget:
        u.resource=surface;
        depthBinding={pinStorage(surface),true};break;
#ifdef FO2_D3DX_LIFTED
    case F::Viewport:
        return args[1] && queueViewport(device,fo2render::readPayload<fo2render::Viewport>(pointer(args[1])));
    case F::Material:
        return args[1] && queueSurfaceMaterial(device,fo2render::readPayload<fo2render::SurfaceMaterial>(pointer(args[1])));
    case F::Transform:
        return args[2] && queueTransform(device,args[1],fo2render::readPayload<fo2render::TransformMatrix>(pointer(args[2])));
#else
    case F::Viewport: case F::Material: case F::Transform: return false;
#endif
    case F::Scissor: case F::MultiplyTransform: return false;
    case F::Declaration: u.resource=pipeline;break;
    case F::VertexFormat: u.value=args[1];break;
    case F::Raster:
#ifdef FO2_D3DX_LIFTED
        u.key=args[1];u.value=args[2];
        if (u.key==keys::raster::SCISSORTESTENABLE && !recordingBlock) {
            scissorEnabled=u.value!=0;
            scissorEnabledKnown=true;
        }
        break;
    case F::TextureStage:
        u.slot=args[1];u.key=args[2];u.value=args[3];break;
#else
    case F::TextureStage: return false;
#endif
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

bool queueClear(fo2render::CommandContext* device,const fo2render::ClearRegion& region,const fo2render::Scissor* rects) {
    if (region.count && !rects) return false;
    Cmd c{};c.context=device;c.op=OpClear;c.store(region);
    if (region.count) c.p0=copyData(rects,size_t(region.count)*sizeof(fo2render::Scissor));
    ++frameStats.clear;
    push(c);
    return true;
}

inline void queueBoundDraw(fo2render::CommandContext* device,uint32_t topology,const fo2render::DrawRange& range) {
    static const bool sparks=[]{const char* e=std::getenv("FO2_SPARKS");return !(e&&e[0]=='0');}();
    if (!range.indexed && !sparks && particleStrip(topology,range.count)) return;
    Cmd c{};
    c.context=device;
    c.op=OpDraw;
    c.store(fo2render::DrawPacket(range));
    c.sampling=materialScope.publish(arenaIndex);
    if (c.sampling) ++passStats.rawLocal;
    push(c);
}

// Guest outputs and handle creation cannot be replayed as setters.
void invalidateReplay(){
}
// A recorded setter never changes the live cache. Reads during recording
// therefore see the same state as the render thread's active device.
bool readValue(const fo2render::StateRead& read,void* out) {
    using F=fo2render::StateField;
    auto& sh=*shadow;
    const void* cached=nullptr;
    unsigned bytes=4;
    switch (read.field) {
    case F::Viewport:
        if (viewportKnown) cached=&viewportShadow;
        bytes=sizeof viewportShadow;
        break;
    case F::Raster:
        if (read.key<256 && sh.rsValid[read.key]) cached=&sh.rs[read.key];
        break;
    case F::Sampler:
        if (read.slot<16 && read.key<16 && sh.ssValid[read.slot][read.key])
            cached=&sh.ss[read.slot][read.key];
        if (auto local=materialScope.sampler(read.slot,read.key)) cached=local;
        break;
    case F::VertexFormat:
        if (sh.fvfValid) cached=&sh.fvf;
        break;
    case F::VertexFloat: case F::PixelFloat: {
        const bool vertex=read.field==F::VertexFloat;
        const unsigned limit=vertex ? 256 : 32;
        if (read.slot>=limit || read.count>limit-read.slot) return false;
        const auto* valid=vertex ? sh.vscValid : sh.pscValid;
        if (std::all_of(valid+read.slot,valid+read.slot+read.count,[](bool v){return v;}))
            cached=vertex ? sh.vsc[read.slot] : sh.psc[read.slot];
        bytes=read.count*16;
        break;
    }
    default:break;
    }
    if (cached) {
        std::memcpy(out,cached,bytes);
        ++stateStats.cached;
        return true;
    }
    ++stateStats.reads;
    ++statSyncs;
    bool ok=false;
    submitFunction([&]{ok=backendReadState(commandContext,read,out);},false);
    if (ok && read.field==F::Viewport) {
        std::memcpy(&viewportShadow,out,sizeof viewportShadow);
        viewportKnown=true;
    }
    return ok;
}

// Compatibility decoder. Resource queries still publish guest handles.
void updateBlockViewport(uint32_t handle,bool restore) {
    auto vb=blockViewports.find(handle);
    if (vb==blockViewports.end()) {
        if (restore) viewportKnown=false;
    } else if (vb->second.has) {
        if (restore) { viewportKnown=vb->second.known;viewportShadow=vb->second.value; }
        else { vb->second.known=viewportKnown;vb->second.value=viewportShadow; }
    }
}

// Keep recording and live mirrors independent. Only the adapter below
// translates numeric methods, guest output pointers and result codes.
bool submitBlock(fo2render::BlockAction action,fo2render::StateScope scope,uint32_t& handle) {
    using A=fo2render::BlockAction;
    using S=fo2render::StateScope;
    Cmd c{};
    c.op=OpStateBlock;
    c.detail=uint16_t(action);
    if (action==A::Capture || action==A::Apply) {
        auto* block=cachedObject(handle);
        if (!block || block->kind!=Kind::StateBlock || !block->snapshot) return false;
        if (action==A::Apply) {
            forgetShadow();
            scissorKnown=scissorEnabledKnown=false;
        }
        updateBlockViewport(handle,action==A::Apply);
        c.snapshot=block->snapshot;
    } else {
        if ((action==A::Begin && recordingBlock) || (action==A::Finish && !recordingBlock)) return false;
        invalidateReplay();
        c.context=commandContext;
        if (action==A::Begin) {
            recordingBlock=true;
            recorded={};
        } else {
            auto block=backendAllocateSnapshot(commandContext);
            c.snapshot=block.get();
            handle=publishSnapshot(std::move(block));
            if (action==A::Finish) {
                recordingBlock=false;
                blockViewports[handle]=recorded;
            } else {
                c.a[0]=uint32_t(scope);
                blockViewports[handle]={scope!=S::Pixel,viewportKnown,viewportShadow};
            }
        }
    }
    push(c);
    ++stateStats.blocks;
    return true;
}

bool queueBlock(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result) {
    using A=fo2render::BlockAction;
    using S=fo2render::StateScope;
    uint32_t handle=args[0];
    if (method==4 || method==5) {
        *count=1;
        return submitBlock(method==4 ? A::Capture : A::Apply,S::All,handle);
    }
    if (method<59 || method>61) return false;
    const auto action=method==60 ? A::Begin : method==61 ? A::Finish : A::Snapshot;
    *count=method==60 ? 1 : method==61 ? 2 : 3;
    const auto out=method==60 ? 0u : args[*count-1];
    const auto scope=method!=59 ? S::All : args[1]==keys::scope::PIXELSTATE ? S::Pixel :
                     args[1]==keys::scope::VERTEXSTATE ? S::Vertex : S::All;
    if ((method!=60 && !out) || (method==59 && (args[1]<keys::scope::ALL || args[1]>keys::scope::VERTEXSTATE)) ||
        !submitBlock(action,scope,handle)) {
        if (!result) return false;
        invalidateReplay();
        if (out) write(out,0);
        *result=keys::status::INVALIDCALL;
        return true;
    }
    if (out) write(out,handle);
    return true;
}
// Storage is borrowed until the ordered release. Decode all guest pointers
// here so even rectangles on the game's stack can be reused immediately.
// Both post passes use the entire current color attachment and an
// origin-aligned rectangle in level zero. Never publish either view.
Fo2CopyResult copyColorToMip(uint32_t texture,uint32_t width,uint32_t height) {
    if (!commandContext || !queue) return FO2_COPY_INVALID;
    auto source=colorBinding.storage;
    if (!colorBinding.known || !asyncTargetsOn()) {
        auto* device=commandContext;
        if (!device) return FO2_COPY_INVALID;
        submitFunction([&]{source=backendAttachment(device,false);},false);
    }
    if (!source) return FO2_COPY_NO_COLOR;
    if (!source->view) return FO2_COPY_INVALID;
    auto* entry=cachedObject(texture);
    if (!entry || entry->kind!=Kind::Texture || !entry->texture) return FO2_COPY_INVALID;
    auto destination=backendMip(entry->texture,0,0);
    if (!destination || !destination->view) return FO2_COPY_INVALID;

    using Transfer=fo2render::SurfaceTransfer;
    const Transfer transfer{Transfer::Kind::Blit,false,
        {0,0,source->view->width,source->view->height},{0,0,width,height}};
    // The guest branches on acquisition failures only. A rejected blit
    // (including self-copy) leaves the destination unchanged and continues.
    if (!backendCanTransfer(transfer,source.get(),destination.get())) return FO2_COPY_READY;
    Cmd c{};
    c.op=OpTransfer;
    c.obj=source.get();
    c.obj2=destination.get();
    c.store(transfer);
    targetPins[arenaIndex].push_back({std::move(source),std::move(destination)});
    dropSurfaceShadows(0);
    push(c);
    ++surfaceStats.transfers;
    return FO2_COPY_READY;
}

// Shared by indirect and lifted resource calls.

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


static std::shared_ptr<fo2render::Image> textureImage(uint32_t handle) {
    auto* object=cachedObject(handle);
    if (!object || !object->references || !object->texture ||
        (object->kind!=Kind::Texture && object->kind!=Kind::Cube)) return {};
    return backendImage(object->texture);
}

// The two loaders compare only width and height. Zero signals a declined
// lookup, including an out-of-range mip. Valid extents are at least 1x1.
uint64_t textureExtent(uint32_t handle,uint32_t level) {
    auto image=textureImage(handle);
    if (!image || level>=image->levels || level>=32) return 0;
    const auto width=std::max(1u,image->width>>level);
    const auto height=std::max(1u,image->height>>level);
    return (uint64_t(height)<<32)|width;
}

void queuePresent() {
    ++frameStats.presented;
    Cmd c{};c.op=OpPresent;c.context=commandContext;
    fo2host::noteGameThread();
    uint64_t frame=presentsQueued.fetch_add(1)+1;
#ifdef FO2_GLES2
    if (fo2host::pipeline::enabled()) fo2host::pipeline::local().queued=fo2host::pipeline::now();
#endif
    push(c,true);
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
        std::fprintf(stderr,"[FO2 MATRIX] writes=%u\n",stateStats.matrices);
        std::fprintf(stderr,"[FO2 REGION] viewports=%u materials=%u\n",stateStats.viewports,stateStats.materials);
        std::fprintf(stderr,"[FO2 RASTER] writes=%u\n",stateStats.raster);
        std::fprintf(stderr,"[FO2 STAGES] resets=%u\n",stateStats.stageResets);
        std::fprintf(stderr,"[FO2 SAMPLER] writes=%u\n",stateStats.samplers);
        std::fprintf(stderr,"[FO2 STATE] direct=%u textures=%u constants=%u programs=%u pipeline=%u legacy=%u blocks=%u directBlocks=%u cached=%u reads=%u noTable=%u noSlot=%u tableHits=%u tableMisses=%u otherHandles=%u\n",
            stateStats.direct,stateStats.texture,stateStats.constants,stateStats.program,stateStats.pipeline,stateStats.legacy,stateStats.blocks,stateStats.directBlocks,stateStats.cached,stateStats.reads,
            stateStats.noTable,stateStats.noSlot,stateStats.tableHits,stateStats.tableMisses,stateStats.otherHandles);
        std::fprintf(stderr,"[FO2 MATERIAL PASS] packets=%u fields=%u barriers=%u captures=%u restores=%u binds=%u local=%u ended=%u localDraws=%u rawLocal=%u\n",
                     passStats.packets,passStats.fields,passStats.barriers,passStats.captures,passStats.restores,passStats.binds,
                     passStats.local,passStats.ended,passStats.localDraws,passStats.rawLocal);
        fo2guest::reportRegisters();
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
        std::fprintf(stderr,"[FO2 queue] per frame: queued=%.0f filtered=%.0f sync=%.1f\n",(published-p0)/240.0,(filtered-f0)/240.0,(statSyncs-s0)/240.0);
        f0=filtered;p0=published;s0=statSyncs;
        std::fprintf(stderr," (async buffer creates %llu, releases %llu, texture creates %llu so far)\n",(unsigned long long)statAsyncCreates,(unsigned long long)statAsyncReleases,(unsigned long long)statAsyncTextureCreates);}
    // At most one frame in flight: wait for the previous Present, then reuse its arena.
    // The wait releases the guest machine so the game's other threads (sound) can run meanwhile.
    {
        FO2_PIPE_SCOPE(Fence);
        waitWithoutGuestMachine([&]{waitDone([&]{return presentsDone.load(std::memory_order_acquire)+1>=frame;},50,0);});
    }
#ifdef FO2_GLES2
    if (fo2host::repeat::enabled()) fo2host::repeat::game().end(frame);
    if (fo2host::pipeline::enabled()) fo2host::pipeline::local().end(frame,false);
#endif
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

// Single producer. Retirement is ordered after all queued draws. Detach
// before releasing the device so frame submission cannot reuse its context.
void forgetDevice(fo2render::CommandContext* context) {
    if (context && context!=commandContext) return;
    commandContext=nullptr;
    deviceHandle=deviceDescriptor=0;
    deviceSerial=0;
    deviceHandleEpoch=~0ull;
    deviceResetPending=false;
}

bool rememberDevice(uint32_t handle) {
    // The game has one device: remember its handle -> native mapping (deviceHandle, commandContext).
    const uint64_t curEpoch=handlesRetiredEpoch.load(std::memory_order_acquire);
    if(handle!=deviceHandle||deviceHandleEpoch!=curEpoch){
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        auto found=objects.find(handle);if(found==objects.end()||found->second.kind!=Kind::Device)return false;
        if (deviceSerial!=found->second.serial) resetBindings();
        deviceDescriptor=found->second.descriptor;
        deviceSerial=found->second.serial;
        commandContext=found->second.context;
        if (!commandContext) return false;
        deviceHandle=handle;deviceHandleEpoch=curEpoch;
    }
    return true;
}

}  // namespace rt
#ifndef FO2_NO_GRAPHICS_FIXTURES
#include "d3d9_render_thread.inc"
#endif
#endif
