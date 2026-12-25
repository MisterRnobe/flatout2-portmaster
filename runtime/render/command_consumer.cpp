#include "../host/scene_repeat.h"
#include "../host/frame_pipeline.h"
#include "command_consumer.h"
#include "geometry_window.h"
#include "group_execution.h"
#include "ray_only_scope.h"
#include "car_probe.h"
#include "../scene/opaque_order.h"
#include "../content/texture_pixels.h"
#include "../host/thread_stats.h"
#include <chrono>
#include <cstdio>
#include <pthread.h>

namespace fo2render::fifo {
static void nameWorker(const char* name) {
#if defined(__APPLE__)
    (pthread_setname_np)(name);
#elif defined(__linux__)
    pthread_setname_np(pthread_self(),name);
#endif
}

void DecodePool::decode(DecodeJob& job){
    job.pixels=texturePixels(job.mode,job.width,job.height,job.raw,job.size);
}
void DecodePool::work(){
    nameWorker("dxt-decode");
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
// The render worker has already consumed every submitted job at stop.
void DecodePool::stop(){
    if(workers.empty())return;
    {std::lock_guard<std::mutex> lock(mutex);stopping=true;}
    workAvailable.notify_all();
    for(auto& worker:workers)worker.join();
    workers.clear();
    stopping=false;
}
bool DecodePool::idle(){
    std::lock_guard<std::mutex> lock(mutex);
    return workers.empty() && queued.empty();
}
bool DecodePool::enabled(){
    static const unsigned threads=[]{const char* e=std::getenv("NFSU2_DECODE_THREADS");return e?unsigned(std::atoi(e)):2u;}();
    if(workers.empty())
        for(unsigned i=0;i<threads&&i<4;++i)workers.emplace_back([this]{work();});
    return threads!=0;
}
void DecodePool::submit(DecodeJob* job){{std::lock_guard<std::mutex> lock(mutex);queued.push_back(job);}workAvailable.notify_one();}
// Waits until a submitted job is decoded (render thread).
void DecodePool::finish(DecodeJob* job){
    std::unique_lock<std::mutex> lock(mutex);
    if(!job->started){  // still queued: decode it here rather than wait behind other levels
        queued.erase(std::find(queued.begin(),queued.end(),job));job->started=true;
        lock.unlock();decode(*job);lock.lock();job->done=true;
    }
    jobFinished.wait(lock,[&]{return job->done;});
    if(job->error)std::rethrow_exception(job->error);
}

void Consumer::finishPresent() {
    presentsDone.fetch_add(1,std::memory_order_release);
    {std::lock_guard<std::mutex> l(doneMutex);}
    doneCv.notify_all();
}
void Consumer::exec(const Cmd& c,const fo2scene::PreparedGeometry* prepared){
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
        {
            FO2_PIPE_SCOPE(Present);
            c.context->presentQueuedFrame();
        }
#ifdef FO2_GLES2
        if (fo2host::repeat::enabled())
            fo2host::repeat::render().end(presentsDone.load(std::memory_order_relaxed)+1);
        if (fo2host::pipeline::enabled())
            fo2host::pipeline::local().end(presentsDone.load(std::memory_order_relaxed)+1,true);
#endif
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
            : executeObjects(c.context,*static_cast<const fo2render::GroupPacket*>(c.p0),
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
#if defined(FO2_IOS) && !defined(FO2_NO_CAR_PROBE)
    case OpCarProbeCamera:
        fo2render::setCarProbeCamera(*static_cast<const fo2render::CarProbeCamera*>(c.p0));break;
#endif
    case OpFunction:{SyncSlot& s=*c.sync;
        try{s.fn();}catch(...){s.error=std::current_exception();}
        s.done.store(true,std::memory_order_release);{std::lock_guard<std::mutex> l(doneMutex);}doneCv.notify_all();break;}
    }
}
void Consumer::run(void (*onFailure)(const char*)){
    nameWorker("render");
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
                FO2_PIPE_SCOPE(Idle);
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
                FO2_PIPE_SCOPE(Geometry);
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
            // A failed Present must still release the producer's frame wait.
            if(c.op==OpPresent)finishPresent();
            onFailure(e.what());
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
}
