// R36S: D3D9 render thread (included by d3d9_bridge.cpp after dispatchGuestD3D9Inner).
//
// The game issues ~30k D3D9 calls per race frame from its one main thread. Executing them (D3D9->GLES
// translation and the Mali driver's CPU work) used to happen on that same thread, so translation and
// driver time added straight onto the game's frame time on one core of the R36S's four. Here every
// D3D9 call executes on a dedicated render thread, which owns the GL context:
//  - "deferred" calls (state setters, shader constants, draws, Present, texture AddRef/Release, state
//    block Capture/Apply) are queued and return D3D_OK at once. Arguments are resolved to native
//    objects and any data they point at (matrices, constants, user-pointer vertices...) is copied
//    into a per-frame arena, because the guest may reuse that memory as soon as the call returns.
//  - every other call is synchronous: the queue drains, the call runs on the render thread through the
//    normal dispatcher, and the guest waits for its result.
// The guest builds frame N+1 while the render thread executes frame N (at most one frame in flight:
// Present N waits for Present N-1). Only the render thread touches GL, the native D3D9 objects and,
// apart from enqueue-time lookups made while it executes only deferred commands, the bridge's maps.
// NFSU2_RENDER_THREAD=0 disables it.
#if defined(NFS_R36S)
#include <condition_variable>
#include <deque>
#include <mutex>
#include <exception>
#include <functional>
#include <pthread.h>
extern "C" void d3d9NoteGameThread();

namespace rt {
enum Op:uint16_t {OpDevice,OpAddRef,OpRelease,OpStateBlock,OpSync,OpFunction,OpRefDelta,OpBufferUpdate,OpTexUpload,OpInstancedDraw,OpSurfaceUpload,
#ifdef FO2_IOS
    OpCarProbeCamera,
#endif
};
struct SyncSlot {uint32_t token=0;const uint32_t* args=nullptr;uint32_t count=0;uint32_t result=0;std::exception_ptr error;std::function<void()> fn;std::atomic<bool> done{false};};
struct Cmd {uint16_t op;uint16_t method;uint32_t a[9];const void* p0;const void* p1;void* obj;void* obj2;SyncSlot* sync;uint8_t rayOnly=0;};

// Ring of queued calls (FO2_QUEUE_BITS, default 16: 65536 calls). A ring small enough for the L2 (12 bits)
// was measured: the cache misses on the stores went, but the game thread then waited on a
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
    uint32_t vs,ps,decl,fvf,ib;uint64_t vsE,psE,declE,ibE;bool vsValid,psValid,declValid,fvfValid,ibValid;
    uint32_t sb[4][3];uint64_t sbE[4];bool sbValid[4];
    float vsc[256][4];bool vscValid[256];
    float psc[32][4];bool pscValid[32];
};
Shadow* shadow=nullptr;
// Only the validity flags are cleared (~1KB): this runs at every synchronous call (buffer locks, ...).
void forgetShadow(){
    if(!shadow){shadow=new Shadow;std::memset(shadow,0,sizeof(Shadow));return;}
    Shadow& s=*shadow;
    std::memset(s.rsValid,0,sizeof s.rsValid);std::memset(s.ssValid,0,sizeof s.ssValid);std::memset(s.tssValid,0,sizeof s.tssValid);
    std::memset(s.texValid,0,sizeof s.texValid);std::memset(s.sbValid,0,sizeof s.sbValid);
    std::memset(s.vscValid,0,sizeof s.vscValid);std::memset(s.pscValid,0,sizeof s.pscValid);
    s.vsValid=s.psValid=s.declValid=s.fvfValid=s.ibValid=false;
}
uint64_t filtered=0;
// GetViewport (dozens a frame in some games) answered from the last viewport set or read, without a synchronous
// call. Unknown after SetRenderTarget (which resets it), a state-block Apply and any other synchronous call.
D3DVIEWPORT9 viewportShadow{};bool viewportKnown=false;
std::unordered_map<uint32_t,IUnknown*> plainSurfaces;   // CreateOffscreenPlainSurface handle -> native (surfaceLockAsync)
// State blocks and the viewport: which blocks hold one (CreateStateBlock(ALL), or a SetViewport recorded
// between Begin/EndStateBlock) and the value their Capture took, so Apply keeps the shadow known.
struct BlockViewport {bool has=false,known=false;D3DVIEWPORT9 value{};};
std::unordered_map<uint32_t,BlockViewport> blockViewports;
bool recordingBlock=false;BlockViewport recorded;
// Reference counts: the game AddRefs/Releases textures thousands of times per frame in pairs. Only the
// net change per object reaches the render thread, at the next synchronous call or Present (a final
// Release is always synchronous, so no object can be destroyed while queued commands use it).
std::vector<Object*> refDirty;  // objects with a pending refDelta (Object nodes are stable; erasure is synchronous)
void flushRefDeltas();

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
void push(const Cmd& c,bool urgent=false){
    uint32_t h=head.load(std::memory_order_relaxed);
    while(h-tail.load(std::memory_order_acquire)>=queueSize){wake();std::this_thread::yield();}
    // The ring (5 MB) is far larger than the caches, so every slot is a miss: the slots a few calls ahead are fetched for
    // writing now (push was 6% of the game thread in a race). The render thread does the same for reading (loop).
    {const char* ahead=reinterpret_cast<const char*>(&queue[(h+4)&(queueSize-1)]);__builtin_prefetch(ahead,1,3);__builtin_prefetch(ahead+64,1,3);}
    queue[h&(queueSize-1)]=c;
#ifdef FO2_METAL
    queue[h&(queueSize-1)].rayOnly=static_cast<uint8_t>(fo2OffcameraRayOnlyDraw());
#endif
    head.store(h+1,std::memory_order_release);
    if(urgent||((h+1)&255u)==0)wake();
}
void flushRefDeltas(){
    if(refDirty.empty())return;
    fo2render::flushReferenceDeltas(refDirty,[](IUnknown* native,int32_t delta){
        Cmd c{};c.op=OpRefDelta;c.obj=native;c.a[0]=static_cast<uint32_t>(delta);push(c);
    });
}
void drain(){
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
    std::vector<uint8_t> rgb565;   // the same pixels as RGB565 when every texel is opaque, else empty
    bool done=false;bool started=false;  // under DecodePool::mutex
};
class DecodePool {
    std::mutex mutex;std::condition_variable workAvailable,jobFinished;
    std::deque<DecodeJob*> queued;std::vector<std::thread> workers;
    static void decode(DecodeJob& job){
        job.pixels=decodeDXT(job.mode,job.width,job.height,job.raw,job.size);
        // what the upload decides on the render thread: an opaque first level stores the texture as RGB565
        const size_t texels=size_t(job.width)*job.height;bool opaque=job.pixels.size()>=texels*4;
        for(size_t i=0;opaque&&i<texels;++i)opaque=job.pixels[i*4+3]==255;
        if(!opaque)return;
        job.rgb565.resize(texels*2);uint16_t* out=reinterpret_cast<uint16_t*>(job.rgb565.data());
        for(size_t i=0;i<texels;++i){const uint8_t* c=&job.pixels[i*4];out[i]=static_cast<uint16_t>(((c[0]>>3)<<11)|((c[1]>>2)<<5)|(c[2]>>3));}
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
std::unordered_map<uint32_t,uint32_t> syncCounts;  // per token, logged every 600 frames
struct HudRec;void hudRecordInvalidate();extern bool hudRecording;
extern bool capActive,capBad;
extern int passMode;extern bool passConflict;
void dropSurfaceShadows(uint32_t parent);
uint32_t syncCall(uint32_t token,const uint32_t* args,uint32_t* count){
    if(hudRecording)hudRecordInvalidate();
    if(passMode==2)passConflict=true;
    if(capActive)capBad=true;
    flushRefDeltas();forgetShadow();++statSyncs;
    SyncSlot slot;slot.token=token;slot.args=args;
    Cmd c{};c.op=OpSync;c.sync=&slot;push(c,true);
    nfsWaitAdd(5,1);syncCounts[token]++;
    const uint32_t syncKind=(token-methodBase)/4096,syncMethod=((token-methodBase)%4096)/16;
    if(syncKind==5&&syncMethod==2)plainSurfaces.erase(args[0]);
    if((syncKind==2&&syncMethod==16)||(syncKind==11&&syncMethod==5))viewportKnown=false;   // Reset, an Apply not queued
    // the calls that write pixels behind the surface copies: Reset, UpdateSurface ... ColorFill, texture locks
    if((syncKind==2&&(syncMethod==16||(syncMethod>=30&&syncMethod<=35)))||(syncKind==3&&syncMethod==19))dropSurfaceShadows(syncKind==3?args[0]:0);
    waitDone([&]{return slot.done.load(std::memory_order_acquire);},50,1);
    if(slot.error)std::rethrow_exception(slot.error);
    if(token==methodBase+2*4096+48*16&&slot.result==0&&args[1]){std::memcpy(&viewportShadow,pointer(args[1]),sizeof(D3DVIEWPORT9));viewportKnown=true;}
    if(syncKind==2&&slot.result==0){
        if(syncMethod==59&&args[2])   // created with the current state captured
            blockViewports[*static_cast<const uint32_t*>(pointer(args[2]))]=BlockViewport{args[1]==D3DSBT_ALL,viewportKnown,viewportShadow};
        if(syncMethod==60){recordingBlock=true;recorded=BlockViewport{};}
        if(syncMethod==61&&args[1]){recordingBlock=false;blockViewports[*static_cast<const uint32_t*>(pointer(args[1]))]=recorded;}
    }
    if(syncKind==2&&(syncMethod==37||syncMethod==47))viewportKnown=false;   // set through this path: read it back
    *count=slot.count;return slot.result;
}
void runOnRenderThread(std::function<void()> fn){
    if(hudRecording)hudRecordInvalidate();
    if(!enabled){fn();return;}
    flushRefDeltas();forgetShadow();
    SyncSlot slot;slot.fn=std::move(fn);
    Cmd c{};c.op=OpFunction;c.sync=&slot;push(c,true);
    waitDone([&]{return slot.done.load(std::memory_order_acquire);});
    if(slot.error)std::rethrow_exception(slot.error);
}

UINT vertexCount(D3DPRIMITIVETYPE t,UINT n){
    switch(t){case D3DPT_POINTLIST:return n;case D3DPT_LINELIST:return n*2;case D3DPT_LINESTRIP:return n+1;
        case D3DPT_TRIANGLELIST:return n*3;case D3DPT_TRIANGLESTRIP:case D3DPT_TRIANGLEFAN:return n+2;default:return 0;}
}
float f32(uint32_t bits){float v;std::memcpy(&v,&bits,4);return v;}

void execDevice(const Cmd& c){
    auto d=static_cast<IDirect3DDevice9*>(c.obj);const uint32_t* a=c.a;
    switch(c.method){
    case 17:d->Present(static_cast<const RECT*>(c.p0),static_cast<const RECT*>(c.p1),reinterpret_cast<HWND>(c.obj2),nullptr);
        presentsDone.fetch_add(1,std::memory_order_release);{std::lock_guard<std::mutex> l(doneMutex);}doneCv.notify_all();break;
    case 30:{POINT p{LONG(int32_t(a[6])),LONG(int32_t(a[7]))};   // UpdateSurface (tryDeferImpl): obj2 source, p1 destination
        d->UpdateSurface(static_cast<IDirect3DSurface9*>(c.obj2),static_cast<const RECT*>(c.p0),static_cast<IDirect3DSurface9*>(const_cast<void*>(c.p1)),a[8]?&p:nullptr);break;}
    case 32:d->GetRenderTargetData(static_cast<IDirect3DSurface9*>(c.obj2),static_cast<IDirect3DSurface9*>(const_cast<void*>(c.p1)));break;
    case 34:{const RECT* r=static_cast<const RECT*>(c.p0);   // StretchRect (tryDeferImpl): obj2 source, p1 destination
        d->StretchRect(static_cast<IDirect3DSurface9*>(c.obj2),(a[6]&1)?&r[0]:nullptr,static_cast<IDirect3DSurface9*>(const_cast<void*>(c.p1)),(a[6]&2)?&r[1]:nullptr,static_cast<D3DTEXTUREFILTERTYPE>(a[5]));break;}
    case 37:d->SetRenderTarget(a[1],static_cast<IDirect3DSurface9*>(c.obj2));break;
    case 39:d->SetDepthStencilSurface(static_cast<IDirect3DSurface9*>(c.obj2));break;
    case 41:d->BeginScene();break;
    case 42:d->EndScene();break;
    case 43:d->Clear(a[1],static_cast<const D3DRECT*>(c.p0),a[3],a[4],f32(a[5]),a[6]);break;
    case 44:d->SetTransform(static_cast<D3DTRANSFORMSTATETYPE>(a[1]),static_cast<const D3DMATRIX*>(c.p0));break;
    case 46:d->MultiplyTransform(static_cast<D3DTRANSFORMSTATETYPE>(a[1]),static_cast<const D3DMATRIX*>(c.p0));break;
    case 47:d->SetViewport(static_cast<const D3DVIEWPORT9*>(c.p0));break;
    case 49:d->SetMaterial(static_cast<const D3DMATERIAL9*>(c.p0));break;
    case 51:d->SetLight(a[1],static_cast<const D3DLIGHT9*>(c.p0));break;
    case 53:d->LightEnable(a[1],a[2]);break;
    case 55:d->SetClipPlane(a[1],static_cast<const float*>(c.p0));break;
    case 57:d->SetRenderState(static_cast<D3DRENDERSTATETYPE>(a[1]),a[2]);break;
    case 65:d->SetTexture(a[1],static_cast<IDirect3DBaseTexture9*>(c.obj2));break;
    case 67:d->SetTextureStageState(a[1],static_cast<D3DTEXTURESTAGESTATETYPE>(a[2]),a[3]);break;
    case 69:d->SetSamplerState(a[1],static_cast<D3DSAMPLERSTATETYPE>(a[2]),a[3]);break;
    case 75:d->SetScissorRect(static_cast<const RECT*>(c.p0));break;
    case 77:d->SetSoftwareVertexProcessing(a[1]);break;
    case 81:d->DrawPrimitive(static_cast<D3DPRIMITIVETYPE>(a[1]),a[2],a[3]);break;
    case 82:d->DrawIndexedPrimitive(static_cast<D3DPRIMITIVETYPE>(a[1]),static_cast<INT>(a[2]),a[3],a[4],a[5],a[6]);break;
    case 83:d->DrawPrimitiveUP(static_cast<D3DPRIMITIVETYPE>(a[1]),a[2],c.p0,a[4]);break;
    case 84:d->DrawIndexedPrimitiveUP(static_cast<D3DPRIMITIVETYPE>(a[1]),a[2],a[3],a[4],c.p0,static_cast<D3DFORMAT>(a[6]),c.p1,a[8]);break;
    case 87:d->SetVertexDeclaration(static_cast<IDirect3DVertexDeclaration9*>(c.obj2));break;
    case 89:d->SetFVF(a[1]);break;
    case 92:d->SetVertexShader(static_cast<IDirect3DVertexShader9*>(c.obj2));break;
    case 94:d->SetVertexShaderConstantF(a[1],static_cast<const float*>(c.p0),a[3]);break;
    case 96:d->SetVertexShaderConstantI(a[1],static_cast<const int*>(c.p0),a[3]);break;
    case 98:d->SetVertexShaderConstantB(a[1],static_cast<const BOOL*>(c.p0),a[3]);break;
    case 100:d->SetStreamSource(a[1],static_cast<IDirect3DVertexBuffer9*>(c.obj2),a[3],a[4]);break;
    case 102:d->SetStreamSourceFreq(a[1],a[2]);break;
    case 104:d->SetIndices(static_cast<IDirect3DIndexBuffer9*>(c.obj2));break;
    case 107:d->SetPixelShader(static_cast<IDirect3DPixelShader9*>(c.obj2));break;
    case 109:d->SetPixelShaderConstantF(a[1],static_cast<const float*>(c.p0),a[3]);break;
    case 111:d->SetPixelShaderConstantI(a[1],static_cast<const int*>(c.p0),a[3]);break;
    case 113:d->SetPixelShaderConstantB(a[1],static_cast<const BOOL*>(c.p0),a[3]);break;
    }
}
// OpInstancedDraw payload: the register numbers (uint16), then the per-instance data from a 16-byte boundary.
inline size_t instanceDataOffset(uint32_t registerCount){return (size_t(registerCount)*2+15)&~size_t(15);}
void exec(const Cmd& c){
#ifdef FO2_METAL
    fo2render::RayOnlyScope rayOnly(c.rayOnly);
#endif
    switch(c.op){
    case OpDevice:execDevice(c);break;
    case OpAddRef:static_cast<IUnknown*>(c.obj)->AddRef();break;
    case OpRefDelta:{int32_t d=static_cast<int32_t>(c.a[0]);auto o=static_cast<IUnknown*>(c.obj);for(;d>0;--d)o->AddRef();for(;d<0;++d)o->Release();break;}
    case OpRelease:static_cast<IUnknown*>(c.obj)->Release();break;
    case OpBufferUpdate:{  // a[0] offset, a[1] size, a[2] lock flags, a[3] 1 = index buffer; p0 the bytes
        void* dst=nullptr;HRESULT hr=c.a[3]?static_cast<IDirect3DIndexBuffer9*>(c.obj)->Lock(c.a[0],c.a[1],&dst,c.a[2]&~D3DLOCK_READONLY)
                                           :static_cast<IDirect3DVertexBuffer9*>(c.obj)->Lock(c.a[0],c.a[1],&dst,c.a[2]&~D3DLOCK_READONLY);
        if(SUCCEEDED(hr)&&dst){std::memcpy(dst,c.p0,c.a[1]);
            if(c.a[3])static_cast<IDirect3DIndexBuffer9*>(c.obj)->Unlock();else static_cast<IDirect3DVertexBuffer9*>(c.obj)->Unlock();}
        break;}
    case OpTexUpload:{  // a[0] level, a[1] size, a[2] pitch, a[3] rows, a[4] row bytes; p0 the bytes; obj2 the DXT shadow
        auto tex=static_cast<IDirect3DTexture9*>(c.obj);const uint32_t level=c.a[0];D3DLOCKED_RECT lr{};
        if(c.obj2){
            auto& t=*static_cast<CompressedTexture*>(c.obj2);auto& raw=t.bytes(0,level);
            std::memcpy(raw.data(),c.p0,std::min<size_t>(raw.size(),c.a[1]));
            const uint32_t w=t.mipWidth(level),h=t.mipHeight(level);
            std::vector<uint8_t> pixels;
            if(c.p1){  // decoded by a worker: uploaded as it is, or through LockRect/UnlockRect when the texture needs that
                std::unique_ptr<DecodeJob> job(static_cast<DecodeJob*>(const_cast<void*>(c.p1)));decodePool.finish(job.get());
                if(job->pixels.size()==size_t(w)*h*4&&backendUploadDecodedLevel(tex,level,job->pixels.data(),job->rgb565.empty()?nullptr:job->rgb565.data()))break;
                pixels=std::move(job->pixels);
            }
            else pixels=decodeDXT(t.mode(),w,h,raw.data(),raw.size());
            if(SUCCEEDED(tex->LockRect(level,&lr,nullptr,0))&&lr.pBits){
                for(uint32_t row=0;row<h;++row)std::memcpy(static_cast<uint8_t*>(lr.pBits)+size_t(row)*lr.Pitch,pixels.data()+size_t(row)*w*4,size_t(w)*4);
                tex->UnlockRect(level);
            }
        }else if(SUCCEEDED(tex->LockRect(level,&lr,nullptr,0))&&lr.pBits){
            D3DSURFACE_DESC desc{};
            if(FAILED(tex->GetLevelDesc(level,&desc)))throw std::runtime_error("D3D9 upload missing texture level");
            const uint32_t rows=blockCompressed(desc.Format)?(desc.Height+3)/4:desc.Height;
            if(c.a[4]>rowBytes(desc.Format,desc.Width))throw std::runtime_error("D3D9 texture upload exceeds row width");
            fo2render::copyUploadRows(lr.pBits,lr.Pitch>0?uint64_t(lr.Pitch)*rows:0,lr.Pitch,
                                     c.p0,c.a[1],c.a[2],c.a[4],c.a[3]);
            tex->UnlockRect(level);
        }
        break;}
    case OpSurfaceUpload:{  // a[0] pitch, a[1] rows, a[2] row bytes; p0 the whole surface (surfaceLockAsync)
        auto surface=static_cast<IDirect3DSurface9*>(c.obj);D3DLOCKED_RECT lr{};
        if(SUCCEEDED(surface->LockRect(&lr,nullptr,D3DLOCK_DISCARD))&&lr.pBits){
            D3DSURFACE_DESC desc{};
            if(FAILED(surface->GetDesc(&desc)))throw std::runtime_error("D3D9 upload missing surface description");
            const uint32_t rows=blockCompressed(desc.Format)?(desc.Height+3)/4:desc.Height;
            if(c.a[2]>rowBytes(desc.Format,desc.Width))throw std::runtime_error("D3D9 surface upload exceeds row width: payload="+std::to_string(c.a[2])+" destination="+std::to_string(rowBytes(desc.Format,desc.Width))+" width="+std::to_string(desc.Width)+" height="+std::to_string(desc.Height)+" format="+std::to_string(desc.Format));
            fo2render::copyUploadRows(lr.pBits,lr.Pitch>0?uint64_t(lr.Pitch)*rows:0,lr.Pitch,
                                     c.p0,uint64_t(c.a[0])*c.a[1],c.a[0],c.a[2],c.a[1]);
            surface->UnlockRect();
        }
        break;}
    case OpStateBlock:{static const bool noBlock=[]{const char* e=std::getenv("FO2_EXP_NOBLOCK");return e&&e[0]=='1';}();if(noBlock)break;}if(c.method==4)static_cast<IDirect3DStateBlock9*>(c.obj)->Capture();else static_cast<IDirect3DStateBlock9*>(c.obj)->Apply();break;
    case OpInstancedDraw:{  // a[0..5] DrawIndexedPrimitive arguments, a[6] registers per instance, a[7] instances; p0 registers then data
        auto device=static_cast<IDirect3DDevice9*>(c.obj);const uint32_t count=c.a[6],instances=c.a[7];
        const auto registers=static_cast<const uint16_t*>(c.p0);
        const auto data=reinterpret_cast<const float*>(static_cast<const uint8_t*>(c.p0)+instanceDataOffset(count));
        if(backendDrawIndexedInstanced(device,c.a,registers,count,instances,data))break;
        for(uint32_t i=0;i<instances;++i){  // no instanced variant: the same draws one by one
            for(uint32_t j=0;j<count;++j)device->SetVertexShaderConstantF(registers[j],data+(size_t(i)*count+j)*4,1);
            device->DrawIndexedPrimitive(static_cast<D3DPRIMITIVETYPE>(c.a[0]),static_cast<INT>(c.a[1]),c.a[2],c.a[3],c.a[4],c.a[5]);
        }
        break;}
#ifdef FO2_IOS
    case OpCarProbeCamera:
        fo2render::setCarProbeCamera(*static_cast<const fo2render::CarProbeCamera*>(c.p0));break;
#endif
    case OpSync:{SyncSlot& s=*c.sync;
        try{s.result=dispatchGuestD3D9Inner(s.token,s.args,&s.count);}catch(...){s.error=std::current_exception();}
        s.done.store(true,std::memory_order_release);{std::lock_guard<std::mutex> l(doneMutex);}doneCv.notify_all();break;}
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
        const uint16_t pop=c.op,pmethod=c.method;
        const auto p0=prof?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point();
        try{exec(c);}catch(const std::exception& e){
#ifdef FO2_METAL
            static bool reported=false;
            if(!reported){reported=true;NFS_RUNTIME_LOG(ANDROID_LOG_ERROR,"NFSU2","Metal rendering failed; stopping guest: %s",e.what());}
            // A failed Present must still release the producer's frame wait.
            if(c.op==OpDevice&&c.method==17){presentsDone.fetch_add(1,std::memory_order_release);{std::lock_guard<std::mutex> l(doneMutex);}doneCv.notify_all();}
            requestGuestRuntimeStop();
#else
            NFS_RUNTIME_LOG(ANDROID_LOG_ERROR,"NFSU2","render thread: %s",e.what());
#endif
        }
        tail.store(t+1,std::memory_order_release);
        if(prof){
            struct Acc{uint64_t ns=0,n=0,slow=0,slowNs=0;};static Acc acc[16][160];static auto last=std::chrono::steady_clock::now();static uint64_t lastPresents=0;
            const auto p1=std::chrono::steady_clock::now();const uint64_t d=std::chrono::duration_cast<std::chrono::nanoseconds>(p1-p0).count();
            Acc& a=acc[pop&15][pmethod<160?pmethod:159];a.ns+=d;++a.n;if(d>300000){++a.slow;a.slowNs+=d;}
            if(p1-last>std::chrono::seconds(4)){
                const uint64_t pd=presentsDone.load();const double f=double(pd-lastPresents?pd-lastPresents:1);lastPresents=pd;last=p1;
                std::string line;char b[160];
                for(int k=0;k<8;++k){Acc* best=nullptr;int bo=0,bm=0;for(int o=0;o<16;++o)for(int m=0;m<160;++m)if(acc[o][m].ns&&(!best||acc[o][m].ns>best->ns)){best=&acc[o][m];bo=o;bm=m;}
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
    const char* e=std::getenv("NFSU2_RENDER_THREAD");enabled=!(e&&e[0]=='0');nfsSetPaceOnGameThread(enabled);
    if(!enabled)return;
    queue=new Cmd[queueSize];running=true;worker=std::thread(loop);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","D3D9 render thread started (NFSU2_RENDER_THREAD=0 disables it)");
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
template<class T>T* cachedNative(uint32_t address){
    if(!address)return nullptr;
    struct Entry{uint32_t address;uint64_t epoch;void* native;};
    static Entry cache[handleCacheSlots];
    Entry& e=cache[handleCacheSlot(address)];
    const uint64_t curEpoch=handlesRetiredEpoch.load(std::memory_order_acquire);
    if(e.address==address&&e.epoch==curEpoch)return static_cast<T*>(e.native);
    T* native=nativeObject<T>(address);
    if(native)e={address,curEpoch,native};
    return native;
}
// Same for the Object records (AddRef/Release of textures: thousands per frame).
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
// Dynamic vertex/index buffers: Lock/Unlock without waiting for the render thread. Each dynamic buffer gets a
// permanent guest-memory copy (filled once from the native buffer); Lock returns a pointer into it, Unlock
// queues the locked range (copied into the frame arena) as a native Lock/memcpy/Unlock on the render thread.
// The game locked a dynamic buffer every race frame, and each synchronous call made the game thread wait
// until the render thread had finished the whole previous frame. Static buffers keep the synchronous path.
struct BufferShadow {uint32_t guest=0,size=0,offset=0,lockSize=0,flags=0;bool locked=false;bool dynamic=false;bool touched=false;uint32_t temp=0;};
std::unordered_map<uint32_t,BufferShadow> bufferShadows;
void forgetBufferShadow(uint32_t address){
    auto it=bufferShadows.find(address);if(it==bufferShadows.end())return;
    if(it->second.guest)freeGuest(it->second.guest);if(it->second.temp)freeGuest(it->second.temp);bufferShadows.erase(it);
}
// A breakpoint for gdb: FO2_VB_LOCK_LOG=1 calls it on some locks of the big dynamic vertex buffers.
extern "C" __attribute__((noinline)) void fo2_lock_mark(uint32_t size){(void)size;__asm__("");}
bool lockBufferAsync(uint32_t kind,const uint32_t* args,uint32_t* count,uint32_t* result){
    Object* o=cachedObject(args[0]);if(!o||static_cast<uint32_t>(o->kind)!=kind)return false;
    auto it=bufferShadows.find(args[0]);
    if(it==bufferShadows.end()){
        uint32_t usage=0,size=0;
        if(kind==6){D3DVERTEXBUFFER_DESC d{};if(FAILED(static_cast<IDirect3DVertexBuffer9*>(o->native)->GetDesc(&d)))return false;usage=d.Usage;size=d.Size;}
        else{D3DINDEXBUFFER_DESC d{};if(FAILED(static_cast<IDirect3DIndexBuffer9*>(o->native)->GetDesc(&d)))return false;usage=d.Usage;size=d.Size;}
        BufferShadow sh;sh.size=size;sh.dynamic=(usage&D3DUSAGE_DYNAMIC)&&size&&size<=(4u<<20);
        if(sh.dynamic){
            sh.guest=allocateGuest(size);if(!sh.guest)return false;
            // Current contents, once (the render thread owns the native buffer).
            void* host=pointer(sh.guest);IUnknown* native=o->native;
            runOnRenderThread([&]{void* src=nullptr;
                HRESULT hr=kind==6?static_cast<IDirect3DVertexBuffer9*>(native)->Lock(0,0,&src,D3DLOCK_READONLY):static_cast<IDirect3DIndexBuffer9*>(native)->Lock(0,0,&src,D3DLOCK_READONLY);
                if(SUCCEEDED(hr)&&src){std::memcpy(host,src,size);if(kind==6)static_cast<IDirect3DVertexBuffer9*>(native)->Unlock();else static_cast<IDirect3DIndexBuffer9*>(native)->Unlock();}
                else std::memset(host,0,size);});
        }
        it=bufferShadows.emplace(args[0],sh).first;
    }
    BufferShadow& sh=it->second;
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
                void* host=pointer(sh.guest);IUnknown* native=o->native;const uint32_t bytes=sh.size;
                runOnRenderThread([&]{void* src=nullptr;
                    HRESULT hr=kind==6?static_cast<IDirect3DVertexBuffer9*>(native)->Lock(0,0,&src,D3DLOCK_READONLY):static_cast<IDirect3DIndexBuffer9*>(native)->Lock(0,0,&src,D3DLOCK_READONLY);
                    if(SUCCEEDED(hr)&&src){std::memcpy(host,src,bytes);if(kind==6)static_cast<IDirect3DVertexBuffer9*>(native)->Unlock();else static_cast<IDirect3DIndexBuffer9*>(native)->Unlock();}
                    else std::memset(host,0,bytes);});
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
bool unlockBufferAsync(uint32_t kind,const uint32_t* args,uint32_t* count,uint32_t* result){
    auto it=bufferShadows.find(args[0]);if(it==bufferShadows.end())return false;
    BufferShadow& sh=it->second;
    if(!sh.dynamic){
        if(!sh.temp||!sh.locked)return false;
        *count=1;sh.locked=false;*result=D3D_OK;
        Object* o=cachedObject(args[0]);
        if(o){Cmd c{};c.op=OpBufferUpdate;c.obj=o->native;c.a[0]=sh.offset;c.a[1]=sh.lockSize;c.a[2]=sh.flags;c.a[3]=kind==7;
            c.p0=copyData(pointer(sh.temp),sh.lockSize);push(c);}
        freeGuest(sh.temp);sh.temp=0;return true;
    }
    *count=1;
    if(!sh.locked){*result=D3DERR_INVALIDCALL;return true;}
    sh.locked=false;*result=D3D_OK;
    if(sh.flags&D3DLOCK_READONLY||!sh.lockSize)return true;
    Object* o=cachedObject(args[0]);if(!o)return true;
    Cmd c{};c.op=OpBufferUpdate;c.obj=o->native;c.a[0]=sh.offset;c.a[1]=sh.lockSize;c.a[2]=sh.flags;c.a[3]=kind==7;
    c.p0=copyData(pointer(sh.guest+sh.offset),sh.lockSize);push(c);return true;
}
// Texture uploads (streamed world textures while driving): LockRect/UnlockRect of a whole level that was
// never locked before (or is locked with DISCARD) no longer wait for the render thread. Lock hands out a
// zeroed guest buffer (what the synchronous path returns for a fresh level); Unlock queues the bytes, and
// the render thread stores them (DXT shadow + CPU decode for the Mali, which has no DXT) and uploads.
// Each synchronous lock/unlock used to wait for the render thread to finish the whole queued frame: the
// game thread spent 75-165 ms in them on frames that streamed 10-30 textures (NFSU2 HITCH lines, v14).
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
        Object* o=cachedObject(args[0]);if(!o||o->kind!=Kind::Texture||!out||level>=16)return false;
        const bool fresh=texTouched.insert(key).second;
        if(off||rect||(flags&D3DLOCK_READONLY)||(!fresh&&!(flags&D3DLOCK_DISCARD))||texLocks.count(key))return false;
        TexLock L;CompressedTexture* ct=o->compressed.texture.get();
        if(ct){if(level>=ct->levels||ct->faces!=1)return false;L.pitch=ct->pitch(level);L.rows=(ct->mipHeight(level)+3)/4;L.rowBytes=L.pitch;}
        else{
            D3DSURFACE_DESC d{};if(FAILED(static_cast<IDirect3DTexture9*>(o->native)->GetLevelDesc(level,&d)))return false;
            if(d.Pool==D3DPOOL_DEFAULT||(d.Usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL)))return false;
            try{L.rowBytes=rowBytes(d.Format,d.Width);}catch(...){return false;}
            L.rows=blockCompressed(d.Format)?(d.Height+3)/4:d.Height;L.pitch=(L.rowBytes+3)&~3u;
        }
        L.size=L.pitch*L.rows;if(!L.size||L.size>(8u<<20))return false;
        L.guest=allocateGuest(L.size);if(!L.guest)return false;std::memset(pointer(L.guest),0,L.size);
        texLocks[key]=L;write(out,L.pitch);write(out+4,L.guest);*count=5;*result=D3D_OK;return true;
    }
    auto it=texLocks.find(key);if(it==texLocks.end())return false;
    TexLock L=it->second;texLocks.erase(it);
    Object* o=cachedObject(args[0]);
    if(o&&o->kind==Kind::Texture){
        Cmd c{};c.op=OpTexUpload;c.obj=o->native;c.obj2=o->compressed.texture.get();
        c.a[0]=level;c.a[1]=L.size;c.a[2]=L.pitch;c.a[3]=L.rows;c.a[4]=L.rowBytes;
        c.p0=copyData(pointer(L.guest),L.size);
        if(CompressedTexture* compressed=o->compressed.texture.get();compressed&&decodePool.enabled()){
            // the same bytes the render thread copies into the shadow (c.p0 lives until the command has run)
            const size_t levelBytes=std::min<size_t>(compressed->bytes(0,level).size(),L.size);
            c.p1=new DecodeJob{compressed->mode(),compressed->mipWidth(level),compressed->mipHeight(level),static_cast<const uint8_t*>(c.p0),levelBytes,{},{},false,false};
            decodePool.submit(static_cast<DecodeJob*>(const_cast<void*>(c.p1)));
        }
        push(c);
    }
    freeGuest(L.guest);*count=2;*result=D3D_OK;return true;
}
// ---- Surface locks without waiting (HUD text textures: dozens of lock/unlock pairs a frame) ----
// A plain texture level (not a render target, not DXT) gets a guest copy of its pixels, read once through the
// render thread. Its locks hand out that copy at once; an unlock that may have written queues the whole surface
// for upload. The copies are dropped by what can change pixels behind them: the device's copy calls
// (UpdateSurface ... ColorFill), Reset, and a lock of the owning texture. A copy belongs to one native surface:
// a handle reused by another object is caught there (the campaign creates and frees textures by the thousand,
// so a global epoch would refill every copy every frame). FO2_ASYNC_SURFACE_LOCKS=0: the synchronous path.
struct SurfaceShadow {uint32_t guest=0,pitch=0,rows=0,rowBytes=0,bpp=0,flags=0,parent=0,serial=0;IUnknown* native=nullptr;bool locked=false,stale=false;};
