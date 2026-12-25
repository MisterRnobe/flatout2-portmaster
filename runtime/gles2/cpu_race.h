#pragma once
#include "backend_probe.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#ifdef __APPLE__
#include <mach/mach.h>
#include <pthread.h>
#endif

#ifdef FO2_RUST_PHYSICS
extern "C" void fo2RustReport();
#endif
namespace fo2render::gles2 {
// Producer only publishes its thread identity. The ordered consumer switches
// the diagnostic at Present boundaries, after all commands for the old frame.
inline std::atomic<bool> singlePassFoliage{true};
inline std::atomic<unsigned> savedFoliageQuads{0};
inline std::atomic<bool> raceUncapped{false};
#ifdef __APPLE__
inline std::atomic<mach_port_t> raceProducer{MACH_PORT_NULL};
inline void noteRaceProducer() {
    raceProducer.store(pthread_mach_thread_np(pthread_self()),std::memory_order_relaxed);
}
inline double raceCpuMs(bool game) {
    auto port=game ? raceProducer.load(std::memory_order_relaxed) : pthread_mach_thread_np(pthread_self());
    thread_basic_info_data_t info{};
    mach_msg_type_number_t n=THREAD_BASIC_INFO_COUNT;
    if (!port || thread_info(port,THREAD_BASIC_INFO,reinterpret_cast<thread_info_t>(&info),&n)!=KERN_SUCCESS)
        return -1;
    return (info.user_time.seconds+info.system_time.seconds)*1000.0+
           (info.user_time.microseconds+info.system_time.microseconds)*0.001;
}
#else
inline void noteRaceProducer() {}
inline double raceCpuMs(bool) { return -1; }
#endif

class CpuRace {
    using Clock=std::chrono::steady_clock;
    static constexpr unsigned warm=8, samples=60;
    // Reverse the order in the second half to balance a changing scene.
    static constexpr bool skip[]={false,true,true,false,true,false,false,true};
    unsigned visible=0,block=0,frame=0,items=0,sprites=0;
    bool scene=false, active=false;
    const bool foliage=std::getenv("FO2_FOLIAGE_AB")!=nullptr;
    const bool shader=std::getenv("FO2_SHADER_AB")!=nullptr;
    const bool stream=shader || std::getenv("FO2_STREAM_AB")!=nullptr;
    const bool profile=std::getenv("FO2_CPU_PROFILE")!=nullptr;
    const bool rendered=std::getenv("FO2_GLES_PROFILE")!=nullptr;
    const bool reverse=std::getenv("FO2_CPU_FIRST")!=nullptr;
    Clock::time_point previous;
    std::array<double,samples> ms{};
    double producer=0,consumer=0;
    bool skipDraw() const {
        if (shader) {
            BackendProbe::fastShaders=skip[block]!=reverse;
            return false;
        }
        if (foliage) {
            const bool lite=skip[block]!=reverse;
            singlePassFoliage.store(lite);
            BackendProbe::clientArrays=lite;
            return false;
        }
        if (stream) {
            BackendProbe::clientArrays=skip[block]!=reverse;
            return false;
        }
        return !rendered && (profile || skip[block]!=reverse);
    }
    void finish(const char* reason) {
        if (shader) BackendProbe::fastShaders=true;
        if (foliage) singlePassFoliage.store(true);
        if (stream || foliage) BackendProbe::clientArrays=true;
        enabled=active=cpuOnly=false;
        raceUncapped.store(false);
#ifdef FO2_RUST_PHYSICS
        fo2RustReport();
#endif
        std::fprintf(stderr,"[CPU RACE] end=%s cap restored\n",reason);
        std::fflush(stderr);
    }
public:
    bool enabled=std::getenv("FO2_CPU_RACE")!=nullptr;
    bool cpuOnly=false;
    ~CpuRace() { if (active) finish("closed"); }
    void mesh(bool race,unsigned count) { scene|=race; items+=count; }
    void sprite() { ++sprites; }
    void readback() { if (active) finish("readback"); }
    void present(bool ok) {
        if (!enabled) return;
        bool race=scene;
        scene=false;
        if (!active) {
            if (!race || ++visible<(stream ? 80u : 120u)) return;
            active=true;
            cpuOnly=skipDraw();
            raceUncapped.store(true);
            std::fprintf(stderr,"[CPU RACE] begin race=%u uncapped\n",visible);
            return;
        }
        if (!race || !ok) { finish(race?"present":"left race"); return; }
        ++visible;
        ++frame;
        if (frame<warm) return;
        auto now=Clock::now();
        if (frame==warm) {
            producer=raceCpuMs(true);
            consumer=raceCpuMs(false);
            if (foliage) savedFoliageQuads.store(0);
            items=sprites=0;
        } else ms[frame-warm-1]=std::chrono::duration<double,std::milli>(now-previous).count();
        previous=now;
        if (frame!=warm+samples) return;
        double game=raceCpuMs(true),render=raceCpuMs(false);
        double total=0;
        for (auto v:ms) total+=v;
        std::sort(ms.begin(),ms.end());
        std::fprintf(stderr,"[CPU RACE] block=%u mode=%s race=%u frames=%u ms=%.2f fps=%.2f median=%.2f p95=%.2f gameCPU=%.2f renderCPU=%.2f items=%u sprites=%u\n",
                     block+1,shader ? (BackendProbe::fastShaders?"fast":"stock") : foliage ? (BackendProbe::clientArrays?"lite":"full") : stream ? (BackendProbe::clientArrays?"client":"full") : cpuOnly?"cpu":"gles",visible,samples,total,samples*1000/total,
                     (ms[samples/2-1]+ms[samples/2])/2,ms[(95*samples-1)/100],producer<0 || game<producer?-1:(game-producer)/samples,
                     consumer<0 || render<consumer?-1:(render-consumer)/samples,items,sprites);
        if (foliage) std::fprintf(stderr,"[FOLIAGE] block=%u savedQuads=%u\n",block+1,savedFoliageQuads.load());
        if (profile || rendered) std::fflush(stderr);
        if (++block==(rendered ? 16 : profile ? 32 : sizeof(skip)/sizeof(skip[0]))) { finish("complete"); return; }
        cpuOnly=skipDraw();
        frame=0;
    }
};
}
