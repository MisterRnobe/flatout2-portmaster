#pragma once
#if defined(FO2_GLES2)
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#ifdef __APPLE__
#include <mach/mach.h>
#include <pthread.h>
#endif

namespace fo2host::pipeline {
using Tick=long long;
inline Tick now() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline Tick cpuUs() {
#ifdef __APPLE__
    thread_basic_info_data_t info{};
    mach_msg_type_number_t n=THREAD_BASIC_INFO_COUNT;
    if (thread_info(pthread_mach_thread_np(pthread_self()),THREAD_BASIC_INFO,
                    reinterpret_cast<thread_info_t>(&info),&n)==KERN_SUCCESS)
        return (Tick(info.user_time.seconds)+info.system_time.seconds)*1000000+
            info.user_time.microseconds+info.system_time.microseconds;
#endif
    return -1;
}
inline bool enabled() {
    static const bool on=std::getenv("FO2_PIPELINE")!=nullptr;
    return on;
}
// Per-thread wall intervals. Entering a child pauses the parent. A Present
// can fall inside an outer scope, so a boundary keeps the current phase.
enum Phase : unsigned {
    Other, Update, Physics, Collision, Frame, World, Observe, Instances, Foliage, Vehicles, Surfaces, Selection, Assembly, Publish, Sorting, Groups, Packets, Trees, Drivers, Enqueue, Meshes, NativeGroup, Setup, Effects, Quads, Hud,
    Fence, Sync, Pace, Idle, Geometry, Mesh, Front, Buffer, Texture, Present, Swap, Count
};
struct Timeline {
    std::array<Tick,Count> spent{};
    Phase current=Other;
    Tick start=0,last=0,cpu=-1,queued=0;
    uint64_t nextFrame=1;
    int sparse=-1;
    unsigned indexHits=0,indicesSaved=0,headerHits=0,meshHits=0;
    Tick skinNs=0;
    unsigned posed=0;
    bool driverNeon() const {
#if defined(__ARM_NEON)
        static const bool ab=std::getenv("FO2_DRIVER_AB")!=nullptr;
        return !ab || nextFrame%4==1 || nextFrame%4==2;
#else
        return false;
#endif
    }
    bool meshReuse() const {
        static const bool ab=std::getenv("FO2_MESH_AB")!=nullptr;
        return !ab || nextFrame%4==1 || nextFrame%4==2;
    }
    unsigned steps=0,draws=0,uploads=0;
    Phase change(Phase next,Tick t) {
        auto old=current;
        spent[old]+=t-last;
        current=next;
        last=t;
        return old;
    }
    void end(uint64_t frame,bool render) {
        const Tick t=now(),used=cpuUs();
        change(current,t);
        if (start) {
            const Tick delta=cpu>=0 && used>=cpu ? used-cpu : -1;
            const auto us=[this](Phase p){return spent[p]/1000;};
            Tick observed=0;
            for (unsigned i=Observe;i<=Setup;++i) observed+=spent[i];
            if (render)
                std::fprintf(stderr,"[PIPE R] id=%llu end=%lld wall=%lld cpu=%lld other=%lld idle=%lld geometry=%lld mesh=%lld front=%lld buffer=%lld texture=%lld present=%lld swap=%lld draws=%u uploads=%u reuse=%d indexHits=%u saved=%u\n",
                    (unsigned long long)frame,t/1000,(t-start)/1000,delta,us(Other),us(Idle),us(Geometry),us(Mesh),
                    us(Front),us(Buffer),us(Texture),us(Present),us(Swap),draws,uploads,int(meshReuse()),indexHits,indicesSaved);
            else
                std::fprintf(stderr,"[PIPE G] id=%llu end=%lld wall=%lld cpu=%lld queued=%lld other=%lld update=%lld physics=%lld collision=%lld frame=%lld world=%lld observe=%lld effects=%lld quads=%lld hud=%lld fence=%lld sync=%lld pace=%lld steps=%u sparse=%d sceneOther=%lld instances=%lld foliage=%lld vehicles=%lld surfaces=%lld selection=%lld assembly=%lld publish=%lld sorting=%lld groups=%lld packets=%lld trees=%lld drivers=%lld enqueue=%lld meshes=%lld nativeGroup=%lld setup=%lld reuse=%d indexHits=%u saved=%u headers=%u repeated=%u neon=%d skin=%lld posed=%u\n",
                    (unsigned long long)frame,t/1000,(t-start)/1000,delta,queued/1000,us(Other),us(Update),
                    us(Physics),us(Collision),us(Frame),us(World),observed/1000,us(Effects),us(Quads),us(Hud),
                    us(Fence),us(Sync),us(Pace),steps,sparse,
                    us(Observe),us(Instances),us(Foliage),us(Vehicles),us(Surfaces),us(Selection),us(Assembly),us(Publish),us(Sorting),us(Groups),us(Packets),us(Trees),
                    us(Drivers),us(Enqueue),us(Meshes),us(NativeGroup),us(Setup),
                    int(meshReuse()),indexHits,indicesSaved,headerHits,meshHits,int(driverNeon()),skinNs/1000,posed);
        }
        indexHits=indicesSaved=headerHits=meshHits=0;
        skinNs=posed=0;
        nextFrame=frame+1;
        sparse=-1;
        spent.fill(0);
        steps=draws=uploads=0;
        start=t;
        cpu=used;
        queued=0;
    }
};
inline Timeline& local() { static thread_local Timeline line; return line; }
struct Scope {
    Timeline* line=nullptr;
    Phase previous=Other;
    explicit Scope(Phase phase) {
        if (!enabled()) return;
        line=&local();
        previous=line->change(phase,now());
        if (phase==Mesh || phase==Front) ++line->draws;
        if (phase==Buffer || phase==Texture) ++line->uploads;
    }
    ~Scope() { if (line) line->change(previous,now()); }
};
}
#define FO2_PIPE_SCOPE(name) fo2host::pipeline::Scope fo2TimedScope(fo2host::pipeline::name)
#else
#define FO2_PIPE_SCOPE(name) ((void)0)
#endif
