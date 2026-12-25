#include "../host/scene_repeat.h"
#include "../host/frame_pipeline.h"
#if defined(__APPLE__)
#include <execinfo.h>
#include <mach-o/dyld.h>
#endif
#include "../content/assets.h"
#ifdef FO2_PACKED_ASSETS
#include "../content/model_tables.h"
#ifndef FO2_DIRECT_MODELS
#include "../content/model_file.h"
#endif
#include "model_surfaces.h"
#include "../scene/model_bindings.h"
#endif
#include <map>
#include "material_layout.h"
#include "../host/thread_stats.h"
#include "material_record.h"
#include "material_source.h"
#include "effect_registers.h"
#include "group_register_check.h"
#include "test_level_script.h"
#include "test_scene_script.h"
#include "scene_ai_park.h"
#include "water_semantic_trace.h"
#include "offcamera_car_scene.h"
#include "scene_shadows.h"
#include "track_audit.h"
#include "scene_visibility.h"
#include "material_group.h"
#include "group_geometry.h"
#include "driver_palette.h"
bool fo2QueueDriverPalette(fo2guest::GroupContext,const fo2guest::DriverPalette&);
static bool submitNativeGroup(const fo2scene::Frame&,uint32_t,bool,bool&,uint32_t*,const char*&);
#include "scene_pose.h"
#include "state_update.h"
#include "../scene/puddle.h"
bool fo2QueueScene(fo2scene::Packet&&);
uintptr_t fo2AuditColorTarget();
unsigned long long fo2AuditUploadSequence();
#include "../render/backend_controls.h"
static void testOffcameraLiftedScope();
#ifndef FO2_IOS
static void testSceneAiLifted();
#endif
static void testPausedRaceRendering();
#include "../host/macos_compat.h"
extern "C" void nfsInstallCrashHandler();
#ifndef __APPLE__
#define fo2Socket socket
#define fo2Accept4 accept4
#endif
#include <set>
#include <condition_variable>
#include "guest_runtime.h"
#include "android_resolution.h"
#include "guest_memory.h"
#ifdef FO2_GLES2
#include "../gles2/cpu_race.h"
#ifdef FO2_SIMULATION_ONLY
static thread_local unsigned simPilot=0,simAI=0,simObserve=0,simPresent=0;
#endif
extern "C" unsigned fo2PipelineEnter(unsigned va) {
    using namespace fo2host::pipeline;
    if (!enabled()) return 0;
    Phase phase;
    switch (va) {
        case 0x478fc0: phase=Update; break;
        case 0x479200: phase=Frame; break;
        case 0x477ec0: phase=Hud; break;
        case 0x4c9dc0: phase=World; break;
        case 0x56c850: phase=Physics; ++local().steps; break;
        case 0x5692b0: phase=Collision; break;
        case 0x58eff0: phase=Effects; break;
        case 0x595000: phase=Quads; break;
        default: return 0;
    }
    return 1+local().change(phase,now());
}
extern "C" void fo2PipelineLeave(unsigned saved) {
    using namespace fo2host::pipeline;
    local().change(Phase(saved-1),now());
}
#endif
#include "guest_heap.h"
#include "runtime_log.h"
#include "frame_pacer.h"
#include "../render/shader_capture.h"
#include "../native/fo2_video_options.h"
#if defined(FO2_RENDER_HOST)
#include "command_stream.h"
#include "session.h"
#include "../render/host_window.h"
#include "frame_submission.h"
#include "display_output.h"
#include "sampler_submission.h"
#include "raster_submission.h"
#include "../render/frame_commands.h"
#if defined(__APPLE__)
#include "surface_blocks.h"
#endif
#ifdef FO2_D3DX_LIFTED
#include "graphics_descriptor.h"
#endif
#ifdef FO2_D3DX_LIFTED
#include "d3d9_inventory.h"
#endif
#include "nfs_widescreen.h"
#include "nfs_exe_addr.h"
#ifndef __APPLE__
#include "fo2_exe_profile.h"   // the lifted exe: page hashes and import slots (scripts/make_exe_profile.py)
#include "fo2_text_tables.h"   // and the switch tables its code reads in .text (scripts/make_text_tables.py)
#endif
#endif
#include <array>
#include <cmath>
#include <tuple>
#include <utility>
#include <unordered_map>
#include <vector>
#include <map>
#include <memory>
#include <mutex>
#include <fstream>
#include <iterator>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <chrono>
#if defined(__APPLE__)
#include <execinfo.h>
#include <dlfcn.h>
#endif
#include <ctime>
#include <thread>
#include <atomic>
#include <unistd.h>
#include <pthread.h>
#include "../platform/files.h"
#include <fcntl.h>
#include <sys/stat.h>
#include <cerrno>
#include <deque>
#ifdef __ANDROID__
#include <aaudio/AAudio.h>
#elif defined(NFS_SDL_AUDIO)
#include <SDL2/SDL.h>
#endif
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
// GDI text (win32_extra_imports.inc): glyphs rasterized from a TrueType font at the requested size.
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../../third_party/stb/stb_truetype.h"

extern "C" {
#include "recomp_types.h"
#include "pe_format.h"
#include "nfs_runtime.h"

// Guest CPU state: per host thread when RECOMP_TLS is __thread (R36S parallel guest threads, see
// HANDOVER 6.18), otherwise one global CPU swapped by State::save/load at machine handovers.
#ifdef RECOMP_TLS_STRUCT
// One struct (recomp_types.h, RECOMP_TLS_STRUCT): registers, flags, x87 window (fp_sp starts in the middle
// of the 256 slots), FPU control word, segments, MMX. Positional: eax..ebp, flags, cur_func, fs/gs base,
// icall_va, fp_top, fp_sp, fpu_cw.
static_assert(sizeof(((RecompCpu*)0)->st_win)/sizeof(double)==RECOMP_X87_SLOTS,"x87 window size");
RECOMP_TLS RecompCpu g_cpu={0,0,0,0,0,0,0,0, 0,0,0,0, 0,0,0,0, 0,RECOMP_X87_SLOTS/2, 0x027f};
#define nfs_icall_va (g_cpu.icall_va)
#else
RECOMP_TLS uint32_t g_eax, g_ecx, g_edx, g_esp, g_ebx, g_esi, g_edi, g_ebp;
#ifndef RECOMP_X87_WINDOW
double g_st[8];
#endif
RECOMP_TLS int g_fp_top;
RECOMP_TLS uint16_t g_fpu_cw = 0x027f;
RECOMP_TLS uint16_t g_seg_cs, g_seg_ds, g_seg_es, g_seg_fs, g_seg_gs, g_seg_ss;
RECOMP_TLS uint64_t g_mm[8];
RECOMP_TLS uint32_t g_fs_base, g_gs_base, g_cur_func;
RECOMP_TLS uint32_t nfs_icall_va;  // VA of the indirect call in flight (arm64_guest.h)
#endif
RECOMP_TLS V128 g_xmm[8];
RECOMP_TLS uint32_t g_mxcsr = 0x1f80;
ptrdiff_t g_mem_base;
uint32_t g_icall_trace[ICALL_TRACE_SIZE], g_icall_from[ICALL_TRACE_SIZE];
uint32_t g_icall_trace_idx, g_icall_count;
extern uint32_t g_cpuid_edx1;   // the lifted code's CPUID leaf 1 EDX (recomp_types.h; guest_kernel.inc, cpuidMaskInit)
}

namespace fo2render { struct MaterialBindings; }
fo2render::MaterialBindings* backendCreateMaterialBindings(unsigned,const std::vector<uint32_t>&,
                                                         const std::vector<uint32_t>&);
bool backendVerifyMaterialPrograms(const fo2render::MaterialBindings*,const std::vector<uint32_t>&,
                                   const std::vector<uint32_t>&);
void fo2ReleaseMaterialBindings(fo2render::MaterialBindings*);
void fo2MaterialBindings(fo2render::MaterialBindings*,unsigned,bool);
bool fo2QueueState(uint32_t,const uint32_t*);
bool fo2QueueBlock(uint32_t,const uint32_t*);
void fo2SetMaterialTexture(std::shared_ptr<BackendTexture>&,uint32_t);
void fo2BindPackedMaterial(const fo2guest::PackedPrograms&,const fo2render::MaterialTextures&,
                           const fo2render::MaterialBindings*);
namespace {
std::atomic<uint32_t> displayWidth{1280},displayHeight{720};
std::atomic<uint32_t> renderWidth{0},renderHeight{0};
std::atomic<unsigned> frameLimit{0};
std::string hex(uint32_t va) {
    std::ostringstream out; out << "0x" << std::hex << std::setw(8) << std::setfill('0') << va;
    return out.str();
}
struct GuestStop : std::runtime_error { using std::runtime_error::runtime_error; };
struct State {
    uint32_t eax{}, ecx{}, edx{}, esp{}, ebx{}, esi{}, edi{}, ebp{}, fs{}, gs{}, cur{};
    uint32_t flags[4]{}, mxcsr{0x1f80};
    uint16_t segments[6]{}, cw{0x027f};
    double st[8]{}; int top{};
    uint64_t mm[8]{}; V128 xmm[8]{};
    void save() {
        eax=g_eax; ecx=g_ecx; edx=g_edx; esp=g_esp; ebx=g_ebx; esi=g_esi; edi=g_edi; ebp=g_ebp;
        fs=g_fs_base; gs=g_gs_base; cur=g_cur_func; mxcsr=g_mxcsr;
        flags[0]=g_flag_k; flags[1]=g_flag_a; flags[2]=g_flag_b; flags[3]=g_flag_cf;
        segments[0]=g_seg_cs; segments[1]=g_seg_ds; segments[2]=g_seg_es;
        segments[3]=g_seg_fs; segments[4]=g_seg_gs; segments[5]=g_seg_ss;
        std::memcpy(st,g_st,sizeof st); top=g_fp_top; cw=g_fpu_cw;
        std::memcpy(mm,g_mm,sizeof mm); std::memcpy(xmm,g_xmm,sizeof xmm);
    }
    void load() const {
        g_eax=eax; g_ecx=ecx; g_edx=edx; g_esp=esp; g_ebx=ebx; g_esi=esi; g_edi=edi; g_ebp=ebp;
        g_fs_base=fs; g_gs_base=gs; g_cur_func=cur; g_mxcsr=mxcsr;
        g_flag_k=flags[0]; g_flag_a=flags[1]; g_flag_b=flags[2]; g_flag_cf=flags[3];
        g_seg_cs=segments[0]; g_seg_ds=segments[1]; g_seg_es=segments[2];
        g_seg_fs=segments[3]; g_seg_gs=segments[4]; g_seg_ss=segments[5];
        std::memcpy(g_st,st,sizeof st); g_fp_top=top; g_fpu_cw=cw;
        std::memcpy(g_mm,mm,sizeof mm); std::memcpy(g_xmm,xmm,sizeof xmm);
    }
};
struct Import { std::string name; recomp_func_t function{}; uint64_t calls{}; bool lockFree{}; recomp_func_t freeFunction{}; };
// R36S (NFS_PARALLEL_GUEST, guest CPU state thread-local through RECOMP_TLS): guest threads run lifted
// code in parallel and hold the machine only inside the runtime (imports, overrides, D3D9 sync calls).
// Before, one guest thread ran at a time, so the game's 100 Hz sound thread and the main thread took
// turns on one core. Enabled right before the game's entry point; NFSU2_PARALLEL_GUEST=0 disables it.
bool parallelGuest=false;
// Which guest threads run without the machine ("free"): only those whose entry point is listed in
// NFSU2_PARALLEL_THREADS (default NFS_SOUND_THREAD_ENTRY: 726117 in v1.0, 7263c7 in v1.2, the game's 100 Hz
// sound/streaming thread). The game's main
// thread and its other workers keep taking turns under the machine: x86 orders stores for every other
// core (TSO), ARM does not, and lifted code has no barriers, so threads that hand data to each other
// through plain memory flags (the movie decoder did: a garbage pointer during the EA logo) must not run
// at the same time. The sound thread talks to the game through Win32 mutexes (barriers in the runtime).
thread_local bool freeRunning=false;
std::vector<uint32_t> freeThreadEntries;
// Entry point of the game's 100 Hz sound/streaming thread, one per SPEED2.EXE (exe_addr_map.py maps 0x00726117
// in v1.0 to 0x007263C7 in v1.2). With the v1.0 address on v1.2 the thread never ran free: it took turns with the
// game thread under the machine, which then waited ~6 ms per frame for it (~25 fps instead of ~27) and the
// sound thread was starved.
// FlatOut 2: FMOD 3.75's mixer thread (0x61DB85) and stream thread (0x617A65). Under the machine they were starved by the
// game thread and starved it in turn: on an RK3326 with music, 104 dry spells of the audio queue and 60 frames over 50 ms
// in one race, against 2 and 1 in parallel. NFSU2_PARALLEL_THREADS= (empty) puts them back under the machine.
#define NFS_SOUND_THREAD_ENTRY "61db85,617a65"
std::unique_ptr<GuestMemory> memory;
std::atomic<bool> guestImageMapped{false};
std::unique_ptr<GuestHeaps> heaps;
// The guest machine lock: FIFO by ticket and recursive per thread, with the
// std::recursive_mutex interface the scheduler code already uses.
//
// std::recursive_mutex is not fair. The game thread releases the machine
// around imports and every 500 us, then asks for it again at once and usually
// wins; the guest audio mixer thread waited behind it, filled its DirectSound
// ring too late, and the mixer replayed stale data ("the sound loops"). The
// same starvation made the Windows build stutter until native32 got a ticket
// lock. Here every unlock hands the machine to the longest waiter.
std::atomic<uint64_t> statMachineLocks{0},statMachineWaits{0},statSyncWaits{0},statSyncNotifies{0};
class MachineMutex {
    std::mutex m_;
    std::condition_variable cv_;
    uint64_t next_=0,serving_=0;
    std::thread::id owner_{};
    unsigned depth_=0;
public:
    void lock(){
        const auto me=std::this_thread::get_id();
        std::unique_lock<std::mutex> l(m_);
        if(owner_==me){++depth_;return;}
        const uint64_t ticket=next_++;
        ++statMachineLocks;
        if(serving_!=ticket){
            ++statMachineWaits;
            const auto t0=std::chrono::steady_clock::now();
            cv_.wait(l,[&]{return serving_==ticket;});
            const uint64_t waited=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-t0).count();
            if(nfsIsGameThread())nfsWaitAdd(2,waited);
            else if(freeRunning){nfsWaitAdd(12,waited);nfsWaitAdd(13,1);}
        }
        owner_=me;depth_=1;
    }
    // True when another thread holds a ticket (is queued for the machine). Called by the owner.
    bool hasWaiters(){std::lock_guard<std::mutex> l(m_);return next_!=serving_+1;}
    bool try_lock(){
        const auto me=std::this_thread::get_id();
        std::lock_guard<std::mutex> l(m_);
        if(owner_==me){++depth_;return true;}
        if(next_!=serving_)return false;
        ++next_;owner_=me;depth_=1;return true;
    }
    // Parallel guest threads (R36S): the owner check, and a full release/re-acquire around guest code.
    bool heldByMe(){std::lock_guard<std::mutex> l(m_);return owner_==std::this_thread::get_id();}
    unsigned releaseAll(){
        unsigned depth;
        {
            std::lock_guard<std::mutex> l(m_);
            if(owner_!=std::this_thread::get_id())return 0;
            depth=depth_;depth_=0;owner_={};++serving_;
            if(next_==serving_)return depth;
        }
        cv_.notify_all();return depth;
    }
    void reacquire(unsigned depth){
        if(!depth)return;
        lock();
        std::lock_guard<std::mutex> l(m_);depth_=depth;
    }
    void unlock(){
        {
            std::lock_guard<std::mutex> l(m_);
            if(--depth_)return;
            owner_={};++serving_;
            if(next_==serving_)return;          // nobody waiting
        }
        cv_.notify_all();
    }
};
MachineMutex machine;
thread_local std::unique_lock<MachineMutex>* machineLease=nullptr;
thread_local uint32_t guestThreadId=1;
std::vector<Import> imports;
std::map<std::string,uint32_t> modules;
thread_local uint32_t lastError=0;
uint32_t imageBase{}, imageSize{}, entry{};
uint32_t resourceRva{},resourceSize{};
// Set and read under the machine lock with no yield in between (lookup -> call):
// plain globals, not thread_local, which cost a TLS descriptor call per COM call.
thread_local uint32_t lastImport{};
std::string hostGameRoot;
#ifdef FO2_IOS
fo2fs::path hostSaveRoot;
#endif
std::string guestLanguage="Spanish";
uint16_t guestUserLanguageID = 0x0409;
bool guestWidescreen=true;
std::atomic<bool> stopRequested{false};
std::atomic<bool> guestPaused{false};
std::chrono::steady_clock::time_point bootDeadline;
std::string guestThreadFault;
bool timerTestActive=false;std::vector<uint32_t> timerTestCalls;
constexpr uint32_t timerTestAddress=0x7b000010u;
bool generatedTestActive=false;unsigned generatedTestCalls=0;
constexpr uint32_t generatedTestTarget=0x7b000020u;
uint32_t read32(uint32_t va);
// Stall diagnostics: where each guest thread last handed the machine over and
// what it was waiting for, dumped when the game stops presenting frames.
struct GuestThreadTrace {
    std::atomic<uint32_t> func{0},handle{0},esp{0};std::atomic<const char*> wait{nullptr};
    std::array<std::atomic<uint32_t>,16> held{};  // critical sections this thread owns (outermost entries)
    void hold(uint32_t cs){for(auto& slot:held){uint32_t empty=0;if(slot.compare_exchange_strong(empty,cs))return;}}
    void release(uint32_t cs){for(auto& slot:held){uint32_t value=cs;if(slot.compare_exchange_strong(value,0))return;}}
    bool holdsLocks() const {
        for(const auto& slot:held){if(slot.load(std::memory_order_acquire)!=0)return true;}
        return false;
    }
    bool holds(uint32_t cs) const {
        if(!cs)return false;
        for(const auto& slot:held){if(slot.load(std::memory_order_acquire)==cs)return true;}
        return false;
    }
};
std::mutex threadTracesMutex;
std::map<uint32_t,std::shared_ptr<GuestThreadTrace>> threadTraces;
thread_local std::shared_ptr<GuestThreadTrace> threadTrace;
GuestThreadTrace& currentTrace(){
    if(!threadTrace){threadTrace=std::make_shared<GuestThreadTrace>();std::lock_guard<std::mutex> lock(threadTracesMutex);threadTraces[guestThreadId]=threadTrace;}
    return *threadTrace;
}
void forgetThreadTrace(){std::lock_guard<std::mutex> lock(threadTracesMutex);threadTraces.erase(guestThreadId);threadTrace.reset();}
struct WaitScope {
    WaitScope(const char* what,uint32_t handle){auto& trace=currentTrace();trace.wait=what;trace.handle=handle;}
    ~WaitScope(){currentTrace().wait=nullptr;}
};
std::atomic<int64_t> lastPresentMs{0};
int64_t steadyMs(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
void startStallWatch(){
    static std::once_flag started;
    std::call_once(started,[]{std::thread([]{
        int64_t reportedFor=0;
        while(!stopRequested.load()){
            std::this_thread::sleep_for(std::chrono::seconds(2));
            int64_t last=lastPresentMs.load(),idle=steadyMs()-last;
            if(guestPaused.load()||idle<12000||reportedFor==last)continue;
            reportedFor=last;
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Guest stall: no frame for %lld s; guest threads:",static_cast<long long>(idle/1000));
            std::lock_guard<std::mutex> lock(threadTracesMutex);
            for(auto& [id,trace]:threadTraces){
                const char* wait=trace->wait.load();uint32_t handle=trace->handle.load();
                std::string detail,held,callers;
                // Read-only peeks at guest memory from this host thread: stable while the guest is stuck.
                if(wait&&!std::strcmp(wait,"EnterCriticalSection")&&memory&&memory->readable(handle,24))
                    detail=" (owner thread "+std::to_string(read32(handle+12))+", count "+std::to_string(read32(handle+8))+")";
                for(auto& slot:trace->held)if(uint32_t cs=slot.load())held+=" "+hex(cs);
                uint32_t esp=trace->esp.load();
                for(unsigned i=0,found=0;memory&&i<256&&found<10;++i){
                    if(!memory->readable(esp+i*4,4))break;
                    uint32_t value=read32(esp+i*4);
                    if(value>=0x401000u&&value<0x75d000u&&recomp_lookup(value)==nullptr){callers+=" "+hex(value);++found;}
                }
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","  thread %u at %08x %s %08x%s; holds:%s; stack:%s",id,trace->func.load(),
                    wait?wait:"running",wait?handle:0u,detail.c_str(),held.empty()?" none":held.c_str(),callers.c_str());
            }
        }
    }).detach();});
}
void yieldGuestMachine(unsigned milliseconds=0,std::chrono::steady_clock::time_point deadline={}) {
    if(parallelGuest&&!machine.heldByMe()){if(milliseconds)std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));return;}
    if(!machineLease||!machineLease->owns_lock())throw GuestStop("Guest scheduler ownership missing");
    // Nothing queued for the machine: a plain yield would only cost an unlock, a syscall and a relock.
    if(!milliseconds&&!machine.hasWaiters())return;
    if(!milliseconds&&currentTrace().holdsLocks())return;
    {auto& trace=currentTrace();trace.func=g_cur_func;trace.esp=g_esp;}
    State saved;saved.save();machineLease->unlock();
    if(deadline!=std::chrono::steady_clock::time_point{})std::this_thread::sleep_until(deadline);
    else if(milliseconds)std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));else std::this_thread::yield();
    machineLease->lock();saved.load();
}
// Blocking waits for guest synchronization objects. Guest threads only touch events, mutexes and
// critical sections while holding the machine, so: read the generation under the machine, test the
// condition, then waitGuestSync(generation) releases the machine and sleeps until any sync object
// changes (notifyGuestSync) or the timeout expires. This replaces 1 ms polling loops that kept every
// worker waking up and contending for the machine lock (see HANDOVER 6.10).
std::mutex guestSyncMutex;
std::condition_variable guestSyncCv;
std::atomic<uint64_t> guestSyncGeneration{0};
// Threads inside waitGuestSync, changed under guestSyncMutex like the generation: a notify that sees none skips the
// futex wake (the game releases its mutexes and leaves critical sections ~100 times a frame, mostly unwatched); a
// waiter that registers later sees the new generation before it sleeps.
unsigned guestSyncWaiters=0;
uint64_t statSyncNotifiesUnwatched=0;
void notifyGuestSync(){
    ++statSyncNotifies;
    bool watched;
    {std::lock_guard<std::mutex> l(guestSyncMutex);guestSyncGeneration.fetch_add(1);watched=guestSyncWaiters!=0;if(!watched)++statSyncNotifiesUnwatched;}
    if(watched)guestSyncCv.notify_all();
}
// ready (optional) is evaluated under guestSyncMutex without the machine: writers change the object
// under the machine and then call notifyGuestSync (which takes guestSyncMutex), so the change is visible.
// Waiters whose own object did not change keep sleeping instead of queueing for the machine.
template<class Ready>
void waitGuestSync(uint64_t seen,unsigned maxMilliseconds,Ready ready){
    ++statSyncWaits;
    if(parallelGuest&&!machine.heldByMe()){
        std::unique_lock<std::mutex> l(guestSyncMutex);
        ++guestSyncWaiters;
        guestSyncCv.wait_for(l,std::chrono::milliseconds(maxMilliseconds),[&]{return stopRequested.load()||(guestSyncGeneration.load()!=seen&&ready());});
        --guestSyncWaiters;
        return;
    }
    if(!machineLease||!machineLease->owns_lock())throw GuestStop("Guest scheduler ownership missing");
    State saved;saved.save();machineLease->unlock();
    {
        std::unique_lock<std::mutex> l(guestSyncMutex);
        ++guestSyncWaiters;
        guestSyncCv.wait_for(l,std::chrono::milliseconds(maxMilliseconds),[&]{return stopRequested.load()||(guestSyncGeneration.load()!=seen&&ready());});
        --guestSyncWaiters;
    }
    machineLease->lock();saved.load();
}
void waitGuestSync(uint64_t seen,unsigned maxMilliseconds){waitGuestSync(seen,maxMilliseconds,[]{return true;});}
void checkGuestProgress() {
    while(guestPaused.load()&&!stopRequested.load())yieldGuestMachine(20);  // sleeps when not holding the machine
    if(stopRequested.load())throw GuestStop("Guest execution cancelled");
    // Imports and lifted back edges can reach this hook many times per frame.
    // Keep cancellation immediate, but amortize full register saves and native
    // scheduler handovers over a short time slice rather than every call.
    // One time slice for whichever guest thread holds the machine.
    static thread_local unsigned checkpoints=0;
    static thread_local auto nextYield=std::chrono::steady_clock::time_point::min();
    if((++checkpoints&63u)==0){
        auto now=std::chrono::steady_clock::now();
        if(bootDeadline!=std::chrono::steady_clock::time_point::max()&&now>bootDeadline)throw GuestStop("CRT bring-up time budget reached at "+hex(g_cur_func));
        // Time slicing only matters while threads take turns; parallel guest code holds no machine.
        if(now>=nextYield&&(!parallelGuest||machine.heldByMe())){
            // FO2_YIELD_WITH_LOCKS=1 (test): hand the machine over even while this thread holds a guest critical section
            static const bool yieldWithLocks=[]{const char* e=std::getenv("FO2_YIELD_WITH_LOCKS");return e&&e[0]=='1';}();
            if(yieldWithLocks||!currentTrace().holdsLocks()){
                if(machine.hasWaiters())yieldGuestMachine();
                nextYield=std::chrono::steady_clock::now()+std::chrono::microseconds(500);
            }
        }
    }
    if(!guestThreadFault.empty())throw GuestStop(guestThreadFault);
}
constexpr uint32_t importBase = 0x7f000000u;
constexpr uint32_t stackBase = 0x20000000u, stackSize = 16u << 20, tib = 0x21000000u;

void* ptr(uint32_t va, uint64_t bytes) { return memory->address(va, bytes); }
uint32_t read32(uint32_t va) { uint32_t v; std::memcpy(&v, ptr(va,4),4); return v; }
void write32(uint32_t va, uint32_t v) { std::memcpy(ptr(va,4),&v,4); }
uint32_t arg(uint32_t index) { return read32(g_esp + 4 + index*4); }
void ret(uint32_t value, uint32_t argc) { g_eax=value; g_esp+=4+argc*4; }
thread_local uint32_t stackTib=0, stackLow=0, stackHigh=0, stackMinEsp=UINT32_MAX;
thread_local bool stackOutsideLogged=false;
void sampleGuestStack() {
    if (!g_fs_base || !memory || !memory->readable(g_fs_base, 12)) return;
    if (stackTib != g_fs_base) {
        stackTib = g_fs_base;
        stackLow = read32(g_fs_base + 8);
        stackHigh = read32(g_fs_base + 4);
        stackMinEsp = stackHigh;
        stackOutsideLogged = false;
    }
    if (g_esp < stackLow || g_esp > stackHigh) {
        if (!stackOutsideLogged) {
            stackOutsideLogged = true;
            NFS_RUNTIME_LOG(ANDROID_LOG_ERROR, "NFSU2", "Guest ESP outside TIB stack: esp=%08x range=%08x-%08x tid=%u",
                            g_esp, stackLow, stackHigh, guestThreadId);
        }
        return;
    }
    if (g_esp < stackMinEsp) stackMinEsp = g_esp;
}
std::string guestString(uint32_t address) {
    if(!address) return {};
    std::string s;
    for(uint32_t i=0;i<32768;++i) {
        char c=*static_cast<char*>(ptr(address+i,1));
        if(!c) return s;
        s.push_back(c);
    }
    throw GuestStop("Unterminated guest string at "+hex(address));
}
std::string lower(std::string s) {
    std::transform(s.begin(),s.end(),s.begin(),[](unsigned char c){return char(std::tolower(c));}); return s;
}
uint32_t allocate(uint32_t bytes) {
    uint32_t result=heaps->alloc(GuestHeaps::process,8,bytes);
    if(!result) throw GuestStop("Guest allocator exhausted");
    return result;
}
// PE static TLS is separate from the Win32 TlsAlloc/TlsGetValue slots.
// FlatOut's networking library reads its module block through FS:[0x2c].
constexpr uint32_t tebStaticTlsOffset = 0x2c;
constexpr uint32_t staticTlsVectorBytes = 16;
std::vector<unsigned char> peTlsTemplate;
void initializeStaticTLS(uint32_t threadTib) {
    if (peTlsTemplate.empty()) return;
    const uint32_t vector = allocate(staticTlsVectorBytes + uint32_t(peTlsTemplate.size()));
    const uint32_t data = vector + staticTlsVectorBytes;
    std::memcpy(ptr(data, peTlsTemplate.size()), peTlsTemplate.data(), peTlsTemplate.size());
    write32(vector, data);
    write32(threadTib + tebStaticTlsOffset, vector);
}
void releaseStaticTLS(uint32_t threadTib) {
    if (const uint32_t vector = read32(threadTib + tebStaticTlsOffset)) {
        heaps->free(GuestHeaps::process, vector);
        write32(threadTib + tebStaticTlsOffset, 0);
    }
}
// A failed check is logged, not fatal: only the online menu needs static TLS, the rest of the game runs without it.
void testStaticTLS(uint32_t mainTib) {
    if (peTlsTemplate.empty()) return;
    const uint32_t otherTib = allocate(4096);
    initializeStaticTLS(otherTib);
    const char* problem = nullptr;
    const uint32_t mainVector = read32(mainTib + tebStaticTlsOffset);
    const uint32_t otherVector = read32(otherTib + tebStaticTlsOffset);
    if (!mainVector || !otherVector) problem = "missing PE static TLS vector";
    else {
        const uint32_t first = read32(mainVector);
        const uint32_t second = read32(otherVector);
        if (!first || !second || first == second ||
            std::memcmp(ptr(first, peTlsTemplate.size()), peTlsTemplate.data(), peTlsTemplate.size()) ||
            std::memcmp(ptr(second, peTlsTemplate.size()), peTlsTemplate.data(), peTlsTemplate.size()))
            problem = "PE static TLS template/isolation failed";
        else {
            *static_cast<unsigned char*>(ptr(second, 1)) ^= 0xff;
            if (*static_cast<unsigned char*>(ptr(first, 1)) != peTlsTemplate.front()) problem = "PE static TLS blocks alias";
        }
    }
    releaseStaticTLS(otherTib);
    heaps->free(GuestHeaps::process, otherTib);
    if (problem) {
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","PE static TLS self-test: %s (online play may not work)",problem);
        std::printf("[FO2] warning: PE static TLS self-test: %s (online play may not work)\n",problem);
        return;
    }
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","PE static TLS template and per-thread isolation passed");
}
void unsupported() {
    uint32_t index = (lastImport-importBase)/16;
    throw GuestStop("HLE pendiente: " + imports.at(index).name + " desde " + hex(g_cur_func));
}
void getVersion() {
    uint32_t out = arg(0), bytes=read32(out);
    if (bytes != 148 && bytes != 156) { ret(0,1); return; }
    std::memset(ptr(out+4,bytes-4),0,bytes-4);
    write32(out+4,5); write32(out+8,1); write32(out+12,2600); write32(out+16,2);
    if (bytes==156) { auto* p=static_cast<unsigned char*>(ptr(out+148,8)); p[6]=1; }
    ret(1,1);
}
// guest_modules.inc (game DLLs run as lifted code) needs callGuest, so it comes later.
uint32_t loadGuestModule(const std::string& name);
bool freeGuestModule(uint32_t handle);
uint32_t guestModuleHandle(const std::string& name);
bool guestModuleExport(uint32_t handle,const std::string& name,uint32_t& va);
bool isGuestModule(uint32_t handle);
void moduleHandle() {
    if(!arg(0)) { ret(imageBase,1); return; }
    auto name=lower(guestString(arg(0)));
    auto separator=name.find_last_of("/\\"); if(separator!=std::string::npos) name=name.substr(separator+1);
    if(name.find('.')==std::string::npos) name+=".dll";
    if(uint32_t loaded=guestModuleHandle(name)) { ret(loaded,1); return; }
    auto module=modules.find(name);
    static std::set<std::string> loggedLookups;
    if(loggedLookups.insert(name).second)
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Module lookup %s",name.c_str());
    if(module==modules.end()) lastError=126;
    ret(module==modules.end()?0:module->second,1);
}
void heapCreate() {
    ret(heaps->create(arg(0),arg(1),arg(2)),3);
}
void heapAlloc() { ret(heaps->alloc(arg(0),arg(1),arg(2)),3); }
void heapFree() { ret(heaps->free(arg(0),arg(2)),3); }
void heapRealloc() { ret(heaps->realloc(arg(0),arg(1),arg(2),arg(3)),4); }
void heapSize() { ret(heaps->size(arg(0),arg(2)),3); }
void heapDestroy() { ret(heaps->destroy(arg(0)),1); }
void getProcessHeap() { ret(GuestHeaps::process,0); }
void getProcAddress();
thread_local uint32_t qpcStreak=0;  // consecutive QueryPerformanceCounter reads (guest_kernel.inc)
#if defined(FO2_RENDER_HOST)
#ifdef FO2_D3DX_LIFTED
thread_local uint32_t d3dToken{};
#endif
void freeD3DGuest(uint32_t address){heaps->free(GuestHeaps::process,address);}
void serviceGuestSound();
// D3D9 methods read at most args[0..9]: copy 12.
void guestFrameLog();
#ifdef FO2_D3DX_LIFTED
// Only used by the bounded startup surface tracer. The stack return word in
// the optimized guest is often the native-call sentinel, not a guest PC.
static std::string startupLiftedCallers(){
    std::string chain;
#if defined(__APPLE__)
    void* frames[32];
    int count=backtrace(frames,32);
    for(int i=1;i<count;++i){
        Dl_info info{};
        if(!dladdr(frames[i],&info)||!info.dli_sname)continue;
        const char* name=info.dli_sname;
        if(*name=='_')++name;
        if(std::strncmp(name,"sub_",4)||std::strspn(name+4,"0123456789abcdefABCDEF")!=8||name[12])continue;
        if(!chain.empty())chain+=',';
        chain+=name+4;
    }
#endif
    return chain.empty()?"unknown":chain;
}
static uint32_t startupHostThread(){
    static std::atomic<uint32_t> next{1};
    static thread_local const uint32_t id=next.fetch_add(1,std::memory_order_relaxed);
    return id;
}
#endif
static long long startupThreadCpuUs(){
#ifdef CLOCK_THREAD_CPUTIME_ID
    timespec t{};
    if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t)==0)return t.tv_sec*1000000LL+t.tv_nsec/1000;
#endif
    return -1;
}
static uint64_t bridgeCalls=0;static std::chrono::nanoseconds bridgeTime{},presentTime{};
#ifdef FO2_GRAPHICS_SITES
// Record both outcomes of a speculative hook and every distinct real token.
// Never dereference a receiver here. A successful Release may have retired it.
extern "C" void fo2_graphics_site(const char* unit,unsigned line,uint32_t value) {
    static std::mutex guard;
    static std::set<std::tuple<std::string,unsigned,uint32_t>> seen;
    std::lock_guard<std::mutex> lock(guard);
    if (seen.emplace(unit,line,value).second)
        std::fprintf(stderr,"[FO2 SITE] %s:%u %08x\n",unit,line,value);
}
#endif
#ifdef FO2_GLES2
#include "scene_read_profile.inc"
#endif
static void finishGuestPresent(Fo2FrameResult result){
#ifdef FO2_GLES2
    static const bool profileReads=std::getenv("FO2_SCENE_READ_PROFILE")!=nullptr;
    if (profileReads) profileSceneReads();
#endif
#ifdef FO2_D3DX_LIFTED
    if (fo2guest::inventory::enabled()) {
        const auto line=fo2guest::inventory::counts().finish(fo2RaceSceneVisible());
        std::fprintf(stderr,"%s\n",line.c_str());
    }
#else
    static const bool phases = std::getenv("FO2_FRAME_PHASES") != nullptr;
    if (phases) {
        static unsigned long long frame = 0;
        std::fprintf(stderr,"[FO2 FRAME] frame=%llu %s\n",++frame,fo2RaceSceneVisible() ? "race" : "frontend");
    }
#endif
    {
        nfs_widescreen_apply_frame_rate();
        lastPresentMs=steadyMs();
        startStallWatch();
        // Diagnostics: NFSU2_IMPORT_STATS=1 logs the most-called imports (per frame) every 600 frames.
        static const bool importStats=std::getenv("NFSU2_IMPORT_STATS")!=nullptr;
        static unsigned statFrames=0;static std::vector<uint64_t> lastCalls;
        if(importStats&&++statFrames%600==0){
            lastCalls.resize(imports.size());
            std::vector<std::pair<uint64_t,size_t>> rows;
            for(size_t i=0;i<imports.size();++i){rows.push_back({imports[i].calls-lastCalls[i],i});lastCalls[i]=imports[i].calls;}
            std::sort(rows.rbegin(),rows.rend());
            static uint64_t l0=0,l1=0,l2=0,l3=0;
            static uint64_t l4=0;
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","sync stats: machine locks %.1f/frame (%.1f waited), guest sync waits %.1f/frame, notifies %.1f/frame (%.1f with nobody waiting)",
                (statMachineLocks-l0)/600.0,(statMachineWaits-l1)/600.0,(statSyncWaits-l2)/600.0,(statSyncNotifies-l3)/600.0,(statSyncNotifiesUnwatched-l4)/600.0);
            l0=statMachineLocks;l1=statMachineWaits;l2=statSyncWaits;l3=statSyncNotifies;l4=statSyncNotifiesUnwatched;
            for(size_t i=0;i<rows.size()&&i<12&&rows[i].first;++i)
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","import stats: %s %.1f/frame%s",imports[rows[i].second].name.c_str(),rows[i].first/600.0,imports[rows[i].second].lockFree?" (lock-free)":"");
        }
    }
    if(result==FO2_FRAME_QUEUED){
#if defined(NFS_R36S)
        static unsigned appliedLimit=0;static auto nextFrame=std::chrono::steady_clock::now();
        unsigned cap=frameLimit.load(std::memory_order_relaxed);
#ifdef FO2_GLES2
        static const bool isolateRender=std::getenv("FO2_ISOLATE_RENDER")!=nullptr;
        if (isolateRender) fo2render::gles2::noteRaceProducer();
        if (fo2render::gles2::raceUncapped.load()) {
            fo2render::gles2::noteRaceProducer();
            cap=0;
        }
#endif
        auto now=std::chrono::steady_clock::now();
        if(cap!=appliedLimit){appliedLimit=cap;nextFrame=now;}
        // Next deadline one period after the previous one, but never in the past: a frame that ran late
        // starts the next period now. (It used to reset only after falling 200 ms behind and then sleep a
        // whole period: at 5 fps that slept 33 ms every other frame.)
        if(cap){nextFrame=std::max(nextFrame+std::chrono::nanoseconds(1000000000ull/cap),now);
            if(nextFrame>now){FO2_PIPE_SCOPE(Pace);std::this_thread::sleep_until(nextFrame);if(nfsIsGameThread())nfsWaitAdd(9,std::chrono::duration_cast<std::chrono::nanoseconds>(nextFrame-now).count());}}
#else
        static FramePacer pacer;
        auto now=std::chrono::steady_clock::now();
        auto deadline=pacer.deadline(now,frameLimit.load(std::memory_order_relaxed));
        // The renderer has returned; guest audio/streaming workers can use the
        // machine while this thread waits. Late frames incur no extra delay.
        if(deadline>now)yieldGuestMachine(0,deadline);
#endif
        static const bool profile=std::getenv("FO2_FRAME_PROFILE")!=nullptr;
        if (profile) {
            static uint64_t frame=0;
            static long long previousCpu=-1;
            static auto previous=now;
            const auto end=std::chrono::steady_clock::now();
            const auto cpu=startupThreadCpuUs();
            ++frame;
            if (previousCpu>=0 && cpu>=previousCpu)
                std::fprintf(stderr,"[FO2 GAME TIME] frame=%llu wall=%lld cpu=%lld pace=%lld\n",
                    (unsigned long long)frame,(long long)std::chrono::duration_cast<std::chrono::microseconds>(end-previous).count(),
                    cpu-previousCpu, (long long)std::chrono::duration_cast<std::chrono::microseconds>(end-now).count());
            previous=end;
            previousCpu=cpu;
        }
        static unsigned frames=0;static uint64_t totalFrames=0;static auto since=std::chrono::steady_clock::now();
        ++totalFrames;
        if(++frames==120){serviceGuestSound();auto now=std::chrono::steady_clock::now();double seconds=std::chrono::duration<double>(now-since).count();
            uint32_t stackUsed=(stackHigh>stackMinEsp)?stackHigh-stackMinEsp:0;
            uint32_t stackSize=(stackHigh>stackLow)?stackHigh-stackLow:0;
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest frame=%llu %.1f FPS over %.2f seconds; bridge ~%.2f ms/frame (present %.2f), %.0f calls/frame; guest stack %u/%u KiB",
                static_cast<unsigned long long>(totalFrames),frames/seconds,seconds,double(bridgeTime.count())/1e6/frames,double(presentTime.count())/1e6/frames,double(bridgeCalls)/frames,stackUsed/1024,stackSize/1024);
            frames=0;since=now;bridgeTime=presentTime=std::chrono::nanoseconds{};bridgeCalls=0;}
    }
}
#ifdef FO2_D3DX_LIFTED
void d3dDispatch(){uint32_t args[32];std::memcpy(args,ptr(g_esp+4,48),48);uint32_t count=0;uint32_t token=d3dToken;
    // Trace only these startup COM methods, before any gameplay frames.
    static const bool startupTrace=[]{const char* e=std::getenv("FO2_STARTUP_TRACE");return e&&e[0]=='1';}();
    static thread_local unsigned startupSurfaceCalls=0;
    const bool startupSurface=startupTrace&&(token==0x7e0050d0u||token==0x7e0050e0u)&&startupSurfaceCalls<128&&
        lastPresentMs.load(std::memory_order_relaxed)==0;
    std::chrono::steady_clock::time_point startupCallStart;
    if(startupSurface){
        ++startupSurfaceCalls;
        auto chain=token==0x7e0050d0u?startupLiftedCallers():"unknown";
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 STARTUP D3D","enter token=%08x object=%08x caller=%08x thread=%u cpu_us=%lld lifted=%s",
            token,args[0],read32(g_esp),startupHostThread(),startupThreadCpuUs(),chain.c_str());
        startupCallStart=std::chrono::steady_clock::now();
    }
    auto finishStartupSurface=[&](uint32_t result){if(startupSurface)
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 STARTUP D3D","leave token=%08x object=%08x result=%08x bridge_ms=%.3f thread=%u cpu_us=%lld",token,args[0],result,
            std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-startupCallStart).count(),startupHostThread(),startupThreadCpuUs());};
    // A declined lock may already have inspected its shadow. Never retry
    // the same producer through a second indirect entry point.
    if(parallelGuest){
        uint32_t result;
        if(tryQueueGuestGraphics(token,args,&count,&result)){
            finishStartupSurface(result);qpcStreak=0;ret(result,count);return;
        }
    }
    qpcStreak=0;  // drawing: not a busy-wait (see performanceCounter)
    // Sample one synchronous call in 64. Native presentation times every frame.
    bool timed=(++bridgeCalls&63u)==0;
    if(timed&&!parallelGuest)sampleGuestStack();  // reads the guest page map: not without the machine
    std::chrono::steady_clock::time_point bridgeStart;if(timed)bridgeStart=std::chrono::steady_clock::now();uint32_t result;
    try{
        if(!parallelGuest || !freeRunning){
            if (parallelGuest || !tryQueueGuestGraphics(token,args,&count,&result))
                result=finishGuestGraphics(token,args,&count);
        } else {
            // Ordered resource operations may allocate guest memory.
            machine.lock();
            try{result=finishGuestGraphics(token,args,&count);}catch(...){machine.unlock();throw;}
            machine.unlock();
        }
    }catch(...){
        NFS_RUNTIME_LOG(ANDROID_LOG_ERROR,"NFSU2","D3D9 guest caller=%08x stack=%08x token=%08x self=%08x",g_cur_func,g_esp,token,args[0]);throw;}
    finishStartupSurface(result);
    if(timed)bridgeTime+=(std::chrono::steady_clock::now()-bridgeStart)*64;
    ret(result,count);}
#endif
#endif
// threadStart: a thread procedure may be stdcall or cdecl; Windows exits the thread right after either.
uint32_t callGuest(uint32_t va,const std::vector<uint32_t>& args,uint32_t cleanup=0,bool threadStart=false);
#include "guest_threads.inc"
#include "guest_files.inc"
#include "guest_kernel.inc"
#include "guest_input.inc"
#include "guest_audio.inc"
#include "guest_network.inc"
#include "win32_extra_imports.inc"
#include "fo2_imports.inc"
#ifdef FO2_D3DX_LIFTED
#include "fo2_msvcrt.inc"
#endif
void testGuestScheduling(){
    State original;original.save();uint32_t savedError=lastError,savedTLS=tlsValues[1087];
    g_eax=0x11223344;g_fs_base=0x21000000;g_st[0]=123.5;g_xmm[7].u64[0]=0x123456789abcdef0ull;
    lastError=111;tlsValues[1087]=0x55;
    bool done=false;std::string failure;
    std::thread worker([&]{
        std::unique_lock<MachineMutex> lease(machine);machineLease=&lease;guestThreadId=9000;
        State fresh;fresh.eax=0xaabbccdd;fresh.fs=0xdead1000;fresh.st[0]=-456.25;fresh.xmm[7].u64[0]=0xfedcba9876543210ull;fresh.load();
        lastError=222;tlsValues[1087]=0xaa;
        try{for(unsigned i=0;i<100;++i){checkGuestProgress();yieldGuestMachine();
            if(g_eax!=0xaabbccdd||g_fs_base!=0xdead1000||g_st[0]!=-456.25||g_xmm[7].u64[0]!=0xfedcba9876543210ull||lastError!=222||tlsValues[1087]!=0xaa)
                throw GuestStop("Guest worker context was not isolated");}}
        catch(const std::exception& error){failure=error.what();}
        forgetThreadTrace();done=true;machineLease=nullptr;
    });
    try{while(!done){checkGuestProgress();yieldGuestMachine(0,std::chrono::steady_clock::now()+std::chrono::milliseconds(1));
        if(g_eax!=0x11223344||g_fs_base!=0x21000000||g_st[0]!=123.5||g_xmm[7].u64[0]!=0x123456789abcdef0ull||lastError!=111||tlsValues[1087]!=0x55)
            failure="Main guest context was not preserved during handover";
    }}catch(const std::exception& error){failure=error.what();}
    machineLease->unlock();worker.join();machineLease->lock();original.load();lastError=savedError;tlsValues[1087]=savedTLS;
    if(!failure.empty())throw GuestStop(failure);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest scheduler passed 100 handovers with separate integer, FS, x87, XMM, TLS and last-error state");
}
void testGuestSoundCaps(){
    State saved;saved.save();
    uint32_t output=allocate(96),device=createSoundObject(1);
    write32(output,96);
    uint32_t result=callGuest(soundMethodBase+0x1000+4*16,{device,output});
    bool ok=result==0&&read32(output)==96&&read32(output+4)==0xf1f&&read32(output+8)==100&&
        read32(output+12)==200000&&read32(output+16)==1&&read32(output+20)==0;
    callGuest(soundMethodBase+0x1000+2*16,{device});heaps->free(GuestHeaps::process,output);saved.load();
    if(!ok)throw GuestStop("DirectSound PCM capabilities regression");
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSMW","DirectSound caps passed: mono/stereo, 8/16-bit, continuous rates, software buffers and guest ABI");
}
recomp_func_t resolveFunction(const std::string& dll, const std::string& name) {
    if((dll=="shfolder.dll"||dll=="shell32.dll")&&name=="SHGetFolderPathA")return shellFolderPath;
    if(dll=="dsound.dll"&&(name=="#1"||name=="DirectSoundCreate"))return directSoundCreate;
    if(dll=="dinput8.dll"&&name=="DirectInput8Create")return directInputCreate;
    if(dll=="gdi32.dll"&&name=="DeleteObject")return deleteGdiObject;
    if(dll=="advapi32.dll"&&name=="RegOpenKeyA")return regOpenKeyA;
    if(dll=="advapi32.dll"&&name=="RegOpenKeyExA")return regOpenKeyExA;
    if(dll=="advapi32.dll"&&name=="RegCloseKey")return regCloseKey;
    if(dll=="advapi32.dll"&&name=="RegQueryValueExA")return regQueryValueExA;
    if(dll=="advapi32.dll"&&name=="RegSetValueExA")return regSetValueExA;
    if(dll=="ws2_32.dll"||dll=="wsock32.dll"){auto found=networkFunctions.find(name);if(found!=networkFunctions.end())return found->second;}
    if(dll=="netapi32.dll"&&name=="Netbios")return netbios;
    if(dll=="tapi32.dll"&&name=="lineInitialize")return lineInitialize;
    if(dll=="tapi32.dll"&&name=="lineShutdown")return lineShutdown;
    if(dll=="user32.dll") {auto found=windowFunctions.find(name);if(found!=windowFunctions.end())return found->second;}
    if(dll=="winmm.dll") {auto found=timerFunctions.find(name);if(found!=timerFunctions.end())return found->second;}
    if (dll == "kernel32.dll") {
        auto resource=resourceFunctions.find(name);if(resource!=resourceFunctions.end())return resource->second;
        auto file=fileFunctions.find(name);if(file!=fileFunctions.end())return file->second;
        auto kernel=kernelFunctions.find(name); if(kernel!=kernelFunctions.end()) return kernel->second;
        if (name=="GetVersionExA") return getVersion;
        if (name=="GetModuleHandleA") return moduleHandle;
        if (name=="HeapCreate") return heapCreate;
        if (name=="HeapAlloc") return heapAlloc;
        if (name=="HeapFree") return heapFree;
        if (name=="HeapReAlloc") return heapRealloc;
        if (name=="HeapSize") return heapSize;
        if (name=="HeapDestroy") return heapDestroy;
        if (name=="GetProcessHeap") return getProcessHeap;
    }
    {auto found=win32x::functions.find(dll+"!"+name);if(found!=win32x::functions.end())return found->second;}
#ifdef FO2_D3DX_LIFTED
    {auto found=fo2::functions.find(dll+"!"+name);if(found!=fo2::functions.end())return found->second;}
#endif
    {auto found=fo2::exeFunctions.find(dll+"!"+name);if(found!=fo2::exeFunctions.end())return found->second;}
    return unsupported;
}
void getProcAddress() {
    uint32_t module=arg(0),namePointer=arg(1);
    auto found=std::find_if(modules.begin(),modules.end(),[&](auto& m){return m.second==module;});
    auto name=namePointer<=0xffff?"#"+std::to_string(namePointer):guestString(namePointer);
    if(uint32_t va;found==modules.end()&&guestModuleExport(module,name,va)) { ret(va,2); return; }
    if(found==modules.end()) { lastError=isGuestModule(module)?127:126; ret(0,2); return; }
    auto full=found->first+"!"+name;
    for(uint32_t i=0;i<imports.size();++i) if(imports[i].name==full) { ret(importBase+i*16,2); return; }
    // Only advertise exports that are actually implemented, not permissive stubs.
    auto fn=resolveFunction(found->first,name);
    if(fn==unsupported) { lastError=127; ret(0,2); return; }
    uint32_t va=importBase+uint32_t(imports.size())*16;
    imports.push_back({full,fn}); ret(va,2);
}

template<class T> T fileStruct(const std::vector<unsigned char>& file, uint64_t offset) {
    if (offset > file.size() || sizeof(T) > file.size()-offset) throw GuestStop("Truncated PE structure");
    T value{}; std::memcpy(&value,file.data()+offset,sizeof value); return value;
}
void moduleRange(uint32_t size, uint32_t rva, uint64_t bytes) {
    if (rva > size || bytes > uint64_t(size)-rva) throw GuestStop("PE image range invalid");
}
std::string moduleString(uint32_t base, uint32_t size, uint32_t rva) {
    moduleRange(size,rva,1); std::string value;
    for (uint32_t i=rva; i<size && value.size()<512; ++i) {
        char c = *static_cast<char*>(ptr(base+i,1)); if (!c) return value; value.push_back(c);
    }
    throw GuestStop("Unterminated PE import name");
}
void imageRange(uint32_t rva, uint64_t bytes) { moduleRange(imageSize,rva,bytes); }
struct PendingModuleImport{uint32_t slot;std::string dll,name;};
std::vector<PendingModuleImport> pendingModuleImports;  // bound by bindGuestModuleImports (guest_modules.inc)
bool isGuestModuleName(const std::string& name);
// Writes an import token into every IAT slot of a mapped image (the exe or a game DLL).
// One import slot (IAT entry) bound by name: from a PE import table, or from the lifted exe's profile.
void bindImportSlot(uint32_t slot, std::string dll, const std::string& name) {
    std::transform(dll.begin(),dll.end(),dll.begin(),[](unsigned char c){return char(std::tolower(c));});
    // Keep retired game slots empty when binding the original PE image.
    if (slot==0x006523BCu || slot==0x006523C4u || slot==0x006523C8u || slot==0x006523CCu) {
        write32(slot,0);
        return;
    }
    if(!modules.count(dll)) modules[dll]=0x71000000u+uint32_t(modules.size())*0x10000u;
    if (isGuestModuleName(dll)) { pendingModuleImports.push_back({slot,dll,name}); write32(slot,0); return; }
#ifdef FO2_D3DX_LIFTED
    // A data import: the slot holds the variable's address (msvcrt's Pentium FDIV flag, 0 = no workaround).
    if (dll=="msvcrt.dll" && name=="_adjust_fdiv") { write32(slot,allocate(4)); return; }
#endif
    if (imports.size()>=4096) throw GuestStop("Too many PE imports");
    uint32_t va=importBase+uint32_t(imports.size())*16;
    imports.push_back({dll+"!"+name,resolveFunction(dll,name)});
    write32(slot,va);
}
void bindImports(uint32_t base, uint32_t size, uint32_t directoryRva, uint32_t directorySize) {
    moduleRange(size,directoryRva,directorySize);
    bool terminated=false;
    for (uint32_t offset=0; uint64_t(offset)+sizeof(pe_import_descriptor)<=directorySize; offset+=sizeof(pe_import_descriptor)) {
        pe_import_descriptor descriptor{};
        std::memcpy(&descriptor,ptr(base+directoryRva+offset,sizeof descriptor),sizeof descriptor);
        if (!descriptor.Name && !descriptor.FirstThunk) { terminated=true; break; }
        auto dll=moduleString(base,size,descriptor.Name);
        uint32_t names=descriptor.OriginalFirstThunk ? descriptor.OriginalFirstThunk : descriptor.FirstThunk;
        for (uint32_t i=0;;++i) {
            uint64_t nameRva=uint64_t(names)+i*4ull, iatRva=uint64_t(descriptor.FirstThunk)+i*4ull;
            if (nameRva>UINT32_MAX || iatRva>UINT32_MAX) throw GuestStop("PE thunk overflow");
            moduleRange(size,uint32_t(nameRva),4); moduleRange(size,uint32_t(iatRva),4);
            uint32_t thunk=read32(base+uint32_t(nameRva)); if (!thunk) break;
            std::string name;
            if (thunk&PE_ORDINAL_FLAG) name="#"+std::to_string(thunk&0xffff);
            else { moduleRange(size,thunk,3); name=moduleString(base,size,thunk+2); }
            bindImportSlot(base+uint32_t(iatRva),dll,name);
        }
    }
    if (!terminated) throw GuestStop("Unterminated PE import descriptors");
}
extern "C" const char nfs_exe_lifted_from[] FO2_WEAK_IMPORT;   // recomp_variant.c
// The launcher (ports/r36s/package/NFSU2.sh) finds this string in the binary to check the exe before starting.
extern "C" __attribute__((used)) const char nfs_exe_built_for[] = NFS_EXE_BUILT_FOR;
#ifndef __APPLE__
extern "C" void fo2AddNotice(const char* text, uint32_t rgba, int seconds);
#endif
void loadImage(const char* path) {
    std::ifstream stream(path,std::ios::binary);
    if (!stream) throw GuestStop("Cannot open game PE");
    std::vector<unsigned char> file((std::istreambuf_iterator<char>(stream)),{});
    auto dos=fileStruct<pe_dos_header>(file,0);
    if (dos.e_magic!=0x5a4d || dos.e_lfanew<0) throw GuestStop("Invalid DOS header");
    auto nt=fileStruct<pe_nt_headers32>(file,dos.e_lfanew);
    if (nt.Signature!=0x4550 || nt.FileHeader.Machine!=0x14c || nt.OptionalHeader.Magic!=0x10b ||
        nt.FileHeader.SizeOfOptionalHeader<sizeof(pe_opt_header32)) throw GuestStop("Expected x86 PE32");
    auto opt=nt.OptionalHeader; imageBase=opt.ImageBase;
#ifdef __APPLE__
    // Apple builds lift the user's local executable and use its own PE layout.
    imageSize=opt.SizeOfImage;
    if (imageBase!=0x400000 || !recomp_lookup(imageBase+opt.AddressOfEntryPoint))
        throw GuestStop("PE layout does not match the lifted " NFS_EXE_NAME " code");
    if (file.size() != NFS_EXE_SIZE)
        throw GuestStop(std::string(NFS_EXE_NAME)+" is "+std::to_string(file.size())+" bytes, but this build was lifted from the "+
                        std::to_string(NFS_EXE_SIZE)+"-byte "+NFS_EXE_ID+" exe");
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","%s %s (%zu bytes) matches the lifted code",NFS_EXE_NAME,NFS_EXE_ID,file.size());
#else
    imageSize=opt.SizeOfImage>0x600000u?fo2exe::kSizeOfImage:std::max(opt.SizeOfImage,fo2exe::kSizeOfImage);   // never over d3dx9_30.dll (0xA00000)
    // The lifted code needs the data of the exe it was lifted from at the same addresses. Other copies of the same
    // build (GOG, Steam, retail patch 1.2) differ in their headers, wrapper, import table or a few strings: their
    // data pages are compared with the lifted exe's (fo2_exe_profile.h) once mapped, and their imports are bound
    // from that profile. A copy whose data mostly differs (another build, or packed / encrypted) is refused.
    if (imageBase!=0x400000) throw GuestStop("PE layout does not match the lifted " NFS_EXE_NAME " code");
#endif
    resourceRva=opt.DataDirectory[2].VirtualAddress;resourceSize=opt.DataDirectory[2].Size;
    memory->commit(imageBase,imageSize);
    imageRange(0,opt.SizeOfHeaders);
    if (opt.SizeOfHeaders>file.size()) throw GuestStop("Truncated PE headers");
    std::memcpy(ptr(imageBase,opt.SizeOfHeaders),file.data(),opt.SizeOfHeaders);
    uint64_t sections=uint64_t(dos.e_lfanew)+24+nt.FileHeader.SizeOfOptionalHeader;
    for (uint32_t i=0;i<nt.FileHeader.NumberOfSections;++i) {
        auto sec=fileStruct<pe_section_header>(file,sections+i*sizeof(pe_section_header));
#ifndef __APPLE__
        if (uint64_t(sec.VirtualAddress)+std::max(sec.VirtualSize,sec.SizeOfRawData)>imageSize) continue;   // a wrapper's section past the image
#endif
        imageRange(sec.VirtualAddress,std::max(sec.VirtualSize,sec.SizeOfRawData));
        if (uint64_t(sec.PointerToRawData)+sec.SizeOfRawData>file.size()) throw GuestStop("Truncated PE section");
        std::memcpy(ptr(imageBase+sec.VirtualAddress,sec.SizeOfRawData),file.data()+sec.PointerToRawData,sec.SizeOfRawData);
    }
#ifndef __APPLE__
    unsigned dataDiff=0,codeDiff=0,otherDiff=0,dataPages=0,codePages=0;std::string diffList;
    for (const auto& page:fo2exe::kPages) {
        uint64_t h=0xcbf29ce484222325ull;const auto* p=static_cast<const uint8_t*>(ptr(page.va,0x1000));
        for (unsigned i=0;i<0x1000;++i) h=(h^p[i])*0x100000001b3ull;
        dataPages+=page.kind==1;codePages+=page.kind==2;
        if (h==page.hash) continue;
        (page.kind==1?dataDiff:page.kind==2?codeDiff:otherDiff)++;
        if (diffList.size()<160) { char b[16]; std::snprintf(b,sizeof b," %08x",page.va); diffList+=b; }
    }
    const bool sameStamp=nt.FileHeader.TimeDateStamp==fo2exe::kTimeDateStamp;
    const bool entryLifted=recomp_lookup(imageBase+opt.AddressOfEntryPoint)!=nullptr;
    const bool exact=!dataDiff&&!codeDiff&&!otherDiff&&sameStamp&&opt.AddressOfEntryPoint==fo2exe::kEntryRva;
    static const bool anyExe=[]{const char* e=std::getenv("FO2_ANY_EXE");return e&&e[0]=='1';}();
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","[FO2 EXE] %zu bytes, build stamp %08x (lifted %08x), entry %08x; pages differing: data %u of %u, code %u of %u, other %u%s%s",
        file.size(),nt.FileHeader.TimeDateStamp,fo2exe::kTimeDateStamp,imageBase+opt.AddressOfEntryPoint,dataDiff,dataPages,codeDiff,codePages,otherDiff,
        diffList.empty()?"":"; at",diffList.c_str());
    // The lifted code reads nothing of .text but the game's switch tables: over a copy whose code differs (a DRM wrapper
    // encrypts it, a protected retail copy rewrites functions), they are written back from the lifted exe.
    if (codeDiff) {
        for (const auto& table:fo2exe::kTextTables) std::memcpy(ptr(table.va,table.size),fo2exe::kTextTableBytes+table.offset,table.size);
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","[FO2 EXE] code differs: %zu switch tables written back",sizeof fo2exe::kTextTables/sizeof fo2exe::kTextTables[0]);
    }
    if (dataDiff>12 && !anyExe)
        throw GuestStop("[FO2 EXE] unsupported FlatOut2.exe: "+std::to_string(dataDiff)+" of "+std::to_string(dataPages)+" data pages and "+
                        std::to_string(codeDiff)+" of "+std::to_string(codePages)+" code pages differ from the 1.2 build the port was made from (another version, or a packed or encrypted exe). FO2_ANY_EXE=1 tries it anyway.");
    entry=imageBase+(entryLifted?opt.AddressOfEntryPoint:fo2exe::kEntryRva);
#else
    entry=imageBase+opt.AddressOfEntryPoint;
#endif
    peTlsTemplate.clear();
    constexpr unsigned peTlsDirectoryIndex = 9;
    constexpr uint32_t peTlsDirectoryBytes = 24;
    if (const auto tls = opt.DataDirectory[peTlsDirectoryIndex]; tls.Size) {
        if (tls.Size < peTlsDirectoryBytes) throw GuestStop("Invalid PE TLS directory");
        imageRange(tls.VirtualAddress, peTlsDirectoryBytes);
        const uint32_t directory = imageBase + tls.VirtualAddress;
        const uint32_t start = read32(directory);
        const uint32_t end = read32(directory + 4);
        const uint32_t index = read32(directory + 8);
        const uint32_t callbacks = read32(directory + 12);
        const uint32_t zeroFill = read32(directory + 16);
        if (end < start || uint64_t(end - start) + zeroFill > 65536)
            throw GuestStop("Invalid PE TLS template");
        const uint32_t initializedBytes = end - start;
        imageRange(index - imageBase, 4);
        if (callbacks) {
            imageRange(callbacks - imageBase, 4);
            if (read32(callbacks)) throw GuestStop("PE TLS callbacks unsupported");
        }
        peTlsTemplate.assign(std::max(1u, initializedBytes + zeroFill), 0);
        if (initializedBytes) {
            imageRange(start - imageBase, initializedBytes);
            std::memcpy(peTlsTemplate.data(), ptr(start, initializedBytes), initializedBytes);
        }
        write32(index, 0); // The executable is the only module with static TLS.
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","PE static TLS: %u initialized, %u zero-fill bytes, module index 0",
                        initializedBytes, zeroFill);
    }
    // Guest VAs stay fixed; the 64-bit host base is ADDR's offset. No PE
    // relocation toward the host address and no executable x86 mapping.
#ifdef __APPLE__
    auto directory=opt.DataDirectory[PE_DIR_IMPORT];
    bindImports(imageBase,imageSize,directory.VirtualAddress,directory.Size);
#else
    if (exact) {
        auto directory=opt.DataDirectory[PE_DIR_IMPORT];
        bindImports(imageBase,imageSize,directory.VirtualAddress,directory.Size);
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","%s %s matches the lifted code",NFS_EXE_NAME,NFS_EXE_ID);
    } else {
        for (const auto& import:fo2exe::kImports) bindImportSlot(import.slot,import.dll,import.name);
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","[FO2 EXE] not the exe the port was made from (%s): imports bound from its profile",NFS_EXE_ID);
        fo2AddNotice("This FlatOut2.exe is not the tested version (GOG / Zoom v2.1.0.9).\n"
                      "The game should work. If you meet a bug, please open an issue:\n"
                      "github.com/badcats72/flatout2-portmaster/issues (with log.txt)",0xFFD060FFu,25);
    }
#endif
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest PE mapped: base=%08x size=%08x entry=%08x; %zu imports bound; %u lifted functions",
        imageBase,imageSize,entry,imports.size(),recomp_dispatch_count);
}
uint32_t callGuest(uint32_t va, const std::vector<uint32_t>& args, uint32_t cleanup, bool threadStart) {
    State saved; saved.save();
    // Parallel guest threads: guest code runs without the machine; the runtime re-takes it on the
    // way back in (import/override trampolines). Restored to the same depth on return.
    const unsigned held=parallelGuest&&freeRunning?machine.releaseAll():0;
    try {
        recomp_func_t fn=recomp_lookup_manual(va);if(!fn)fn=recomp_lookup(va);
        if (!fn) fn=recomp_lookup_import(va);
        if (!fn) throw GuestStop("No guest function at " + hex(va));
        for (auto it=args.rbegin();it!=args.rend();++it) { g_esp-=4; write32(g_esp,*it); }
        g_esp-=4; write32(g_esp,RECOMP_RETADDR);
        fn(); g_esp+=cleanup;
        if (g_esp!=saved.esp&&!(threadStart&&g_esp+4u*uint32_t(args.size())==saved.esp)) throw GuestStop("Guest call stack imbalance at " + hex(va));
        uint32_t result=g_eax; machine.reacquire(held); saved.load(); return result;
    } catch (...) { machine.reacquire(held); saved.load(); throw; }
}
#if defined(__APPLE__)
#include "startup_surface_cache.inc"
#endif
#if defined(NFS_R36S)
uint32_t saveGameBitmap(uint32_t filename,uint32_t rect) {
    constexpr uint32_t invalid=0x8876086cu,failed=0x80004005u;
    fo2guest::BitmapRect crop{};
    if (!filename || (rect && !memory->readable(rect,sizeof crop))) return invalid;
    if (rect) std::memcpy(&crop,ptr(rect,sizeof crop),sizeof crop);
    const auto path=gamePath(guestString(filename));
    std::vector<uint8_t> bytes;
    const auto status=guestFrameBitmap(rect ? &crop : nullptr,bytes);
    if (status) return status;
    std::ofstream file(path,std::ios::binary|std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    file.close();
    return file ? 0 : failed;
}
#endif
#include "guest_modules.inc"
void testLiftedCopy() {
    uint32_t source=allocate(128), dest=allocate(128);
    for (unsigned i=0;i<128;++i) static_cast<unsigned char*>(ptr(source,128))[i]=static_cast<unsigned char>(i^0xa5);
    g_esi=0x11111111; g_edi=0x22222222; g_xmm[7].u64[0]=0xfedcba9876543210ull;
    auto stack=g_esp;
    for (uint32_t length : {0u,1u,3u,4u,7u,63u,127u}) {
        std::memset(ptr(dest,128),0xcc,128);
        auto result=callGuest(0x401000,{dest,source,length},12);
        if (result!=length || std::memcmp(ptr(dest,length),ptr(source,length),length) ||
            static_cast<unsigned char*>(ptr(dest,128))[length]!=0xcc || g_esp!=stack ||
            g_esi!=0x11111111 || g_edi!=0x22222222 || g_xmm[7].u64[0]!=0xfedcba9876543210ull)
            throw GuestStop("Lifted copy/callback state validation failed");
    }
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Real lifted sub_00401000 passed 7 copy/cdecl stack cases on a 64-bit host");
}
void timerTestCallback(){timerTestCalls.push_back(arg(0));ret(0,5);}
void testGuestTimers(){
    auto imported=[&](const std::string& name){for(uint32_t i=0;i<imports.size();++i)if(imports[i].name==name)return importBase+i*16;throw GuestStop("Timer test import unavailable");};
    uint32_t set=imported("winmm.dll!timeSetEvent"),kill=imported("winmm.dll!timeKillEvent");
    auto wait=[&](unsigned count){auto until=std::chrono::steady_clock::now()+std::chrono::seconds(2);while(timerTestCalls.size()<count){if(std::chrono::steady_clock::now()>until)throw GuestStop("Timer callback deadline failed");checkGuestProgress();yieldGuestMachine(1);}};
    timerTestActive=true;timerTestCalls.clear();
    try{
        auto first=callGuest(set,{2,0,timerTestAddress,0,0x100});if(!first)throw GuestStop("Timer creation failed");wait(1);
        if(timerTestCalls[0]!=first||timerHandles.count(first))throw GuestStop("One-shot timer retirement failed");
        auto worker=timerWorker->id;
        auto periodic=callGuest(set,{2,0,timerTestAddress,0,0x101});wait(3);
        if(callGuest(kill,{periodic})||timerHandles.count(periodic))throw GuestStop("Periodic timer cancellation failed");
        size_t after=timerTestCalls.size();auto cancelled=callGuest(set,{20,0,timerTestAddress,0,0x100});
        if(callGuest(kill,{cancelled}))throw GuestStop("Pending timer cancellation failed");
        auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(25);while(std::chrono::steady_clock::now()<until){checkGuestProgress();yieldGuestMachine(1);}
        if(timerTestCalls.size()!=after||!timerHandles.empty()||timerWorker->id!=worker||guestThreads.size()!=1)throw GuestStop("Timer cancellation/worker reuse failed");
        timerTestActive=false;
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Timer worker passed: one-shot, periodic, synchronous cancel, pending cancel, retirement and single-thread reuse");
    }catch(...){timerTestActive=false;for(auto& timer:timerHandles)timer.second->cancelled=true;timerHandles.clear();throw;}
}
std::vector<std::array<uint32_t,4>> windowDestroyTestEvents;
uint32_t windowDestroyTestRoot{},windowDestroyTestChild{},windowDestroyTestDestroy{},windowDestroyTestQuit{};
bool windowDestroyTestValid=true,windowDestroyTestReenter=false;
uint32_t windowDestroyTestTrigger{};
void windowDestroyTestProcedure(){
    const uint32_t handle=arg(0),message=arg(1),wparam=arg(2),lparam=arg(3);
    windowDestroyTestEvents.push_back({handle,message,wparam,lparam});
    if((message==2||message==0x82)&&!windows.count(handle))windowDestroyTestValid=false;
    if(windowDestroyTestTrigger&&windowDestroyTestTrigger==message){windowDestroyTestTrigger=0;
        if(callGuest(windowDestroyTestDestroy,{handle})!=1)windowDestroyTestValid=false;}
    if(handle==windowDestroyTestRoot&&message==2){
        if(!windows.count(windowDestroyTestChild))windowDestroyTestValid=false;
        if(windowDestroyTestReenter){windowDestroyTestReenter=false;
            if(callGuest(windowDestroyTestDestroy,{handle})!=1)windowDestroyTestValid=false;}
        callGuest(windowDestroyTestQuit,{0xf02ee});
    }
    if(handle==windowDestroyTestRoot&&message==0x82&&windows.count(windowDestroyTestChild))windowDestroyTestValid=false;
    ret(message==0x81?1:0,4);
}
void testGuestWindowDestruction(){
    if(!windows.empty())throw GuestStop("Window lifecycle test requires an empty window table");
    if(windowFunctions.at("DestroyWindow")!=destroyWindow)throw GuestStop("DestroyWindow import not bound");
    const auto originalImports=imports.size();
    const uint32_t savedNext=nextWindow,savedActive=activeWindow,savedCapture=captureWindow,
        savedImport=lastImport,savedError=lastError;
    const uint32_t procedure=importBase+uint32_t(imports.size())*16;
    imports.push_back({"selftest!WindowProcedure",windowDestroyTestProcedure});
    windowDestroyTestDestroy=importBase+uint32_t(imports.size())*16;
    imports.push_back({"selftest!DestroyWindow",destroyWindow});
    windowDestroyTestQuit=importBase+uint32_t(imports.size())*16;
    imports.push_back({"selftest!PostQuitMessage",postQuitMessage});
    const uint32_t defaultProc=importBase+uint32_t(imports.size())*16;
    imports.push_back({"selftest!DefWindowProcA",defaultWindowProc});
    const uint32_t positionProc=importBase+uint32_t(imports.size())*16;
    imports.push_back({"selftest!SetWindowPos",setWindowPos});
    const uint32_t createProc=importBase+uint32_t(imports.size())*16;
    imports.push_back({"selftest!CreateWindowExA",createWindowEx});
    const std::string className="__FO2_WINDOW_LIFECYCLE_TEST__";
    windowClasses.emplace(className,GuestWindowClass{0xfeee,procedure,0,0,0,className});
    std::vector<uint32_t> handles;
    auto add=[&](uint32_t parent,uint32_t style){
        uint32_t h=nextWindow++;
        windows.emplace(h,GuestWindow{procedure,0,style,0,parent,0,42,8,0,0,640,480,true,{}});
        handles.push_back(h);return h;
    };
    auto cleanup=[&]{
        for(auto h:handles)windows.erase(h);
        for(auto it=paintContexts.begin();it!=paintContexts.end();)
            if(std::find(handles.begin(),handles.end(),it->second)!=handles.end())it=paintContexts.erase(it);else ++it;
        {std::lock_guard<std::mutex> lock(messageMutex);
            windowMessages.erase(std::remove_if(windowMessages.begin(),windowMessages.end(),[&](const GuestMessage& m){
                return std::find(handles.begin(),handles.end(),m.hwnd)!=handles.end()||(m.message==0x12&&m.wparam==0xf02ee);
            }),windowMessages.end());}
        imports.resize(originalImports);nextWindow=savedNext;activeWindow=savedActive;captureWindow=savedCapture;
        lastImport=savedImport;lastError=savedError;windowDestroyTestRoot=0;windowDestroyTestTrigger=0;
        windowClasses.erase(className);windowDestroyTestEvents.clear();
    };
    try{
        windowDestroyTestEvents.clear();windowDestroyTestValid=true;windowDestroyTestReenter=true;
        const uint32_t root=add(0,0),child=add(root,0x40000000u),other=add(0,0);
        windowDestroyTestRoot=root;windowDestroyTestChild=child;
        activeWindow=root;captureWindow=child;
        paintContexts[0xf007ee01]=root;paintContexts[0xf007ee02]=child;paintContexts[0xf007ee03]=other;
        {std::lock_guard<std::mutex> lock(messageMutex);
            for(uint32_t h:{root,child,other})windowMessages.push_back({h,0x400,0,0,messageTime()});}
        windows.at(root).ownerThread=guestThreadId+1;
        if(callGuest(windowDestroyTestDestroy,{root})||!windows.count(root)||!windowDestroyTestEvents.empty())
            throw GuestStop("DestroyWindow accepted a window owned by another thread");
        windows.at(root).ownerThread=guestThreadId;
        if(callGuest(windowDestroyTestDestroy,{root})!=1||!windowDestroyTestValid||windows.count(root)||windows.count(child)||
           !windows.count(other)||activeWindow||captureWindow||paintContexts.count(0xf007ee01)||paintContexts.count(0xf007ee02)||
           paintContexts.at(0xf007ee03)!=other)throw GuestStop("DestroyWindow cleanup/ownership failed");
        std::vector<std::pair<uint32_t,uint32_t>> order;
        bool parentNotify=false;
        for(const auto& event:windowDestroyTestEvents){
            if(event[1]==2||event[1]==0x82)order.push_back({event[0],event[1]});
            if(event[0]==root&&event[1]==0x210&&event[2]==((42u<<16)|2)&&event[3]==child)parentNotify=true;
        }
        const std::vector<std::pair<uint32_t,uint32_t>> expected={{root,2},{child,2},{child,0x82},{root,0x82}};
        if(order!=expected||!parentNotify)throw GuestStop("DestroyWindow callback order/reentry failed");
        {std::lock_guard<std::mutex> lock(messageMutex);bool quit=false,unrelated=false;
            for(const auto& m:windowMessages){if(m.hwnd==root||m.hwnd==child)throw GuestStop("Destroyed window retained queued messages");
                quit|=m.message==0x12&&m.wparam==0xf02ee;unrelated|=m.hwnd==other;}
            if(!quit||!unrelated)throw GuestStop("DestroyWindow discarded quit/unrelated messages");}
        if(callGuest(windowDestroyTestDestroy,{root})||lastError!=1400||callGuest(windowDestroyTestDestroy,{0}))
            throw GuestStop("DestroyWindow invalid handle behavior failed");
        const uint32_t close=add(0,0);windowDestroyTestEvents.clear();windowDestroyTestRoot=0;
        if(callGuest(defaultProc,{close,0x10,0,0})||windows.count(close))throw GuestStop("DefWindowProc WM_CLOSE did not destroy window");
        if(windowDestroyTestEvents.size()!=2||windowDestroyTestEvents[0][1]!=2||windowDestroyTestEvents[1][1]!=0x82)
            throw GuestStop("WM_CLOSE destruction notifications failed");
        // Position/creation callbacks may destroy their own window. The
        // caller must re-resolve the handle rather than use a saved reference.
        for(uint32_t trigger:{0x46u,0x47u}){
            const uint32_t moving=add(0,0);windowDestroyTestEvents.clear();windowDestroyTestTrigger=trigger;
            const uint32_t result=callGuest(positionProc,{moving,0,2,3,320,240,0});
            if(windows.count(moving)||result!=(trigger==0x46?0u:1u)||!windowDestroyTestValid)
                throw GuestStop("SetWindowPos retained a window destroyed by its callback");
            for(const auto& event:windowDestroyTestEvents)if(event[1]==5)
                throw GuestStop("SetWindowPos sent WM_SIZE after destruction");
        }
        windowDestroyTestEvents.clear();windowDestroyTestTrigger=0x81;
        const uint32_t creating=nextWindow;handles.push_back(creating);
        if(callGuest(createProc,{0,0xfeee,0,0,0,0,320,240,0,0,0,0})||windows.count(creating))
            throw GuestStop("CreateWindowEx returned a window destroyed during WM_NCCREATE");
        for(const auto& event:windowDestroyTestEvents)if(event[1]==1)
            throw GuestStop("CreateWindowEx sent WM_CREATE after destruction");
        windowDestroyTestEvents.clear();
        const uint32_t created=callGuest(createProc,{0,0xfeee,0,0,0,0,320,240,0,0,0,0});
        if(!created||!windows.count(created))throw GuestStop("CreateWindowEx normal creation failed");
        handles.push_back(created);
        if(callGuest(windowDestroyTestDestroy,{created})!=1)throw GuestStop("Created window destruction failed");
        cleanup();
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest window lifecycle passed: owner thread, child notifications, reentry, WM_CLOSE, creation/position callback destruction, capture/paint cleanup and preserved quit messages");
    }catch(...){cleanup();throw;}
}

void testGuestFileTime(){
    auto imported=[&](const std::string& name){for(uint32_t i=0;i<imports.size();++i)if(imports[i].name==name)return importBase+i*16;throw GuestStop("File-time import unavailable");};
    uint32_t local=imported("kernel32.dll!FileTimeToLocalFileTime"),system=imported("kernel32.dll!FileTimeToSystemTime");
    uint32_t data=allocate(48);uint64_t epoch=116444736000000000ull+1234ull*10000ull;
    std::memset(ptr(data,48),0xa5,48);std::memcpy(ptr(data,8),&epoch,8);
    bool okay=callGuest(local,{data,data+8})==1&&read32(data+8)==uint32_t(epoch)&&read32(data+12)==uint32_t(epoch>>32)
        &&callGuest(system,{data+8,data+16})==1;
    const uint16_t expected[]={1970,1,4,1,0,0,1,234};
    okay=okay&&!std::memcmp(ptr(data+16,16),expected,16)&&read32(data+32)==0xa5a5a5a5u;
    okay=okay&&callGuest(local,{data,data})==0;
    uint64_t invalid=0x8000000000000000ull;std::memcpy(ptr(data,8),&invalid,8);
    okay=okay&&callGuest(system,{data,data+16})==0;
    heaps->free(GuestHeaps::process,data);
    if(!okay)throw GuestStop("Guest file-time conversion self-check failed");
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest UTC FILETIME conversions passed: epoch, milliseconds, guards and invalid input");
}
void testGuestCriticalSections(){
    auto imported=[&](const std::string& name){for(uint32_t i=0;i<imports.size();++i)if(imports[i].name=="kernel32.dll!"+name)return importBase+i*16;throw GuestStop("Critical-section import unavailable");};
    uint32_t initialize=imported("InitializeCriticalSection"),enter=imported("EnterCriticalSection"),leave=imported("LeaveCriticalSection"),remove=imported("DeleteCriticalSection");
    uint32_t data=allocate(32);std::memset(ptr(data,32),0xa5,32);
    callGuest(initialize,{data});callGuest(enter,{data});callGuest(enter,{data});
    bool okay=read32(data+8)==2&&read32(data+12)==guestThreadId&&read32(data+24)==0xa5a5a5a5u;
    callGuest(remove,{data});okay=okay&&criticalSections.count(data)&&pendingCriticalDeletes.count(data);
    callGuest(leave,{data});okay=okay&&read32(data+8)==1&&criticalSections.count(data);
    callGuest(leave,{data});okay=okay&&!criticalSections.count(data)&&!pendingCriticalDeletes.count(data)&&read32(data+8)==0;
    callGuest(initialize,{data});callGuest(remove,{data});okay=okay&&!criticalSections.count(data);
    heaps->free(GuestHeaps::process,data);

    // Deadlock cycle resolution test: Thread 1 holds csA and requests csB; Worker 9001 holds csB and requests csA.
    uint32_t csA=allocate(32),csB=allocate(32);
    callGuest(initialize,{csA});callGuest(initialize,{csB});
    callGuest(enter,{csA});
    std::atomic<bool> workerHoldsB{false},workerDone{false};
    std::thread deadlockWorker([&]{
        std::unique_lock<MachineMutex> lease(machine);machineLease=&lease;guestThreadId=9001;
        uint32_t workerStack=allocate(64*1024);
        State fresh;fresh.esp=workerStack+64*1024-64;fresh.load();
        callGuest(enter,{csB});
        workerHoldsB=true;
        notifyGuestSync();
        callGuest(enter,{csA});
        callGuest(leave,{csA});
        callGuest(leave,{csB});
        heaps->free(GuestHeaps::process,workerStack);
        forgetThreadTrace();
        workerDone=true;
        notifyGuestSync();
        machineLease=nullptr;
    });
    while(!workerHoldsB.load()){checkGuestProgress();waitGuestSync(guestSyncGeneration.load(),5);}
    while(true){
        {
            std::lock_guard<std::mutex> lock(threadTracesMutex);
            auto it=threadTraces.find(9001);
            if(it!=threadTraces.end()&&it->second){
                const char* w=it->second->wait.load();
                if(w&&!std::strcmp(w,"EnterCriticalSection")&&it->second->handle.load()==csA)break;
            }
        }
        checkGuestProgress();waitGuestSync(guestSyncGeneration.load(),5);
    }
    callGuest(enter,{csB});
    bool deadlockPassed=read32(csA+12)==guestThreadId&&read32(csB+12)==guestThreadId;
    callGuest(leave,{csB});
    callGuest(leave,{csA});
    machineLease->unlock();
    deadlockWorker.join();
    machineLease->lock();
    callGuest(remove,{csA});callGuest(remove,{csB});
    heaps->free(GuestHeaps::process,csA);heaps->free(GuestHeaps::process,csB);
    okay=okay&&deadlockPassed&&workerDone.load();

    if(!okay)throw GuestStop("Guest critical-section retirement self-check failed");
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest critical sections passed recursion, owner, guards, deferred retirement, reinitialization and deadlock resolution");
}
thread_local uint32_t dynamicThunkAddress{};
void generatedTestCallback(){++generatedTestCalls;ret(read32(arg(0)),0);}
void dynamicThunk(){
    uint32_t start=dynamicThunkAddress,pc=start;
    // (parallel guest threads: the lookup already checked the address is committed, see recomp_lookup_manual)
    if((!parallelGuest&&!memory->readable(start,5))||read32(start)!=0x24748b56u||*static_cast<uint8_t*>(ptr(start+4,1))!=8)
        throw GuestStop("Invalid generated callback at "+hex(start));
    uint32_t originalEsi=g_esi,esi=0,eax=g_eax,ecx=g_ecx,originalEsp=g_esp;
    unsigned saved=0,arguments=0,totalArguments=0;bool pending=false,stackCleared=false,popped=false,compared=false;int comparison=0;
    // Direct calls (NFSU2_THUNK_FAST, default on): the sound mixer runs these chains hundreds of times a
    // frame, and callGuest per target (a std::vector of arguments, a full CPU-state save/restore, three
    // lookups and a machine release/re-acquire) cost more than the targets. A generated chain is plain
    // cdecl x86 (push esi; call; add esp), so it calls the lifted target the way the x86 call would: esi
    // pushed, return address, callee pops nothing. The machine is released once for the whole chain (callGuest
    // released it around every call; the interpreter between calls only touches guest memory). Targets with
    // a runtime override (or the self-tests) still go through callGuest.
    static const bool fastCalls=[]{const char* e=std::getenv("NFSU2_THUNK_FAST");return !e||std::atoi(e)!=0;}();
    const unsigned held=fastCalls&&parallelGuest&&freeRunning?machine.releaseAll():0;
    struct Reacquire{unsigned depth;~Reacquire(){machine.reacquire(depth);}} reacquireOnExit{held};
    struct TargetSlot{uint32_t va;recomp_func_t fn;};
    static thread_local TargetSlot targets[256];
    auto callTarget=[&](uint32_t target)->uint32_t{
        if(generatedTestActive&&target==generatedTestTarget)return callGuest(target,{esi},4);
        // The lookup also validates the target (the chain may only call lifted code), once per target.
        TargetSlot& slot=targets[(target>>2)&255];
        if(slot.va!=target){
            const recomp_func_t lifted=recomp_lookup(target);
            if(!lifted)throw GuestStop("Generated callback calls unlifted "+hex(target));
            slot.va=target;slot.fn=nfs_override_lookup(target)?nullptr:lifted;
        }
        if(!fastCalls||generatedTestActive||timerTestActive||!slot.fn)return callGuest(target,{esi},4);
        const uint32_t sp=g_esp,cur=g_cur_func;
        g_eax=eax;g_ecx=ecx;g_esi=esi;
        g_esp=sp-4;write32(g_esp,esi);g_esp-=4;write32(g_esp,RECOMP_RETADDR);
        slot.fn();g_esp+=4;g_cur_func=cur;
        if(g_esp!=sp)throw GuestStop("Guest call stack imbalance at "+hex(target));
        g_esi=originalEsi;
        return g_eax;
    };
    auto byte=[&](){return *static_cast<const uint8_t*>(ptr(pc++,1));};
    auto word=[&](){uint32_t value=read32(pc);pc+=4;return value;};
    for(unsigned steps=0;steps<4096&&pc-start<65536;++steps){
        uint32_t instruction=pc;uint8_t op=byte();
        if(op==0x56){if(!saved){saved=1;}else{++arguments;++totalArguments;pending=true;stackCleared=false;}continue;}
        if(op==0xe8&&pending){int32_t delta=static_cast<int32_t>(word());uint32_t target=pc+delta;
            eax=callTarget(target);pending=false;continue;}
        if(op==0x83){uint8_t form=byte(),delta=byte();
            if(form==0xc6){esi+=int8_t(delta);compared=false;continue;}
            if(form==0xc4&&uint32_t(int32_t(int8_t(delta)))==arguments*4&&!pending){stackCleared=true;arguments=0;compared=false;continue;}
        }
        if(op==0x81){uint8_t form=byte();uint32_t delta=word();
            if(form==0xc6){esi+=delta;compared=false;continue;}
            if(form==0xc4&&delta==arguments*4&&!pending){stackCleared=true;arguments=0;compared=false;continue;}
        }
        if(op==0x89){uint8_t form=byte();uint32_t offset;
            if(form==0x86)offset=word();else if(form==0x46)offset=byte();else throw GuestStop("Generated callback store form pending");
            write32(esi+offset,eax);continue;}
        if(op==0x8b){uint8_t form=byte();
            if(form==0x74||form==0xb4){uint8_t sib=byte();uint32_t offset=form==0x74?uint32_t(int32_t(int8_t(byte()))):word();
                if(sib==0x24&&saved&&offset==4*(saved+arguments)+4){esi=read32(originalEsp+4);continue;}}
            if(form==0x46){eax=read32(esi+byte());continue;}
            if(form==0x06){eax=read32(esi);continue;}
            if(form==0x4e){ecx=read32(esi+uint32_t(int32_t(int8_t(byte()))));continue;}
            if(form==0x8e){ecx=read32(esi+word());continue;}
            if(form==0x0e){ecx=read32(esi);continue;}
            if(form==0xc1){eax=ecx;continue;}
        }
        if(op==0x3b&&byte()==0xc1){comparison=int32_t(eax)<int32_t(ecx)?-1:int32_t(eax)>int32_t(ecx)?1:0;compared=true;continue;}
        if(op==0x0f&&byte()==0xaf){uint8_t form=byte();
            if(form==0x46){eax*=read32(esi+uint32_t(int32_t(int8_t(byte()))));compared=false;continue;}
            if(form==0x86){eax*=read32(esi+word());compared=false;continue;}
            if(form==0x06){eax*=read32(esi);compared=false;continue;}
        }
        if(op>=0x7c&&op<=0x7f&&compared){int8_t delta=int8_t(byte());bool taken=op==0x7c?comparison<0:op==0x7d?comparison>=0:op==0x7e?comparison<=0:comparison>0;
            if(taken){uint32_t target=pc+int32_t(delta);if(target<start||target-start>=65536)throw GuestStop("Generated callback branch outside budget");pc=target;}continue;}
        if(op==0xc6&&byte()==0x46&&byte()==0&&byte()==0){*static_cast<uint8_t*>(ptr(esi,1))=0;continue;}
        if(op==0x03||op==0x2b){uint8_t form=byte();uint32_t offset;
            if(form==0x46)offset=uint32_t(int32_t(int8_t(byte())));else if(form==0x86)offset=word();else if(form==0x06)offset=0;else throw GuestStop("Generated callback arithmetic form pending");
            if(op==0x03)eax+=read32(esi+offset);else eax-=read32(esi+offset);compared=false;continue;}
        if(op==0x5e&&stackCleared&&!pending){popped=true;continue;}
        if(op==0xc3&&popped&&saved&&totalArguments>0&&!arguments){g_eax=eax;g_ecx=ecx;g_esi=originalEsi;g_esp=originalEsp+4;
            static unsigned completed=0;if(++completed<=3)NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Generated x86 callback translated: %08x, %u operations",start,steps+1);
            return;}
        uint32_t fault=instruction;
        if(memory->readable(fault,32)){
            const auto* raw=static_cast<const uint8_t*>(ptr(fault,32));std::ostringstream dump;
            for(unsigned i=0;i<32;++i)dump<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(raw[i]);
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Generated callback start=%08x offset=%03x bytes=%s",start,fault-start,dump.str().c_str());
        }
        throw GuestStop("Generated callback opcode pending at "+hex(fault));
    }
    NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Generated callback budget reached start=%08x pc=%08x arguments=%u",start,pc,arguments);
    throw GuestStop("Generated callback did not return at "+hex(start));
}
void testGeneratedCallbacks(){
    uint32_t code=allocate(2048),data=allocate(840);std::vector<uint8_t> bytes;
    auto emit=[&](std::initializer_list<uint8_t> values){bytes.insert(bytes.end(),values.begin(),values.end());};
    auto word=[&](uint32_t value){for(unsigned i=0;i<4;++i)bytes.push_back(uint8_t(value>>(i*8)));};
    emit({0x56,0x8b,0x74,0x24,0x08});
    for(unsigned i=0;i<100;++i){emit({0x56,0xe8});word(generatedTestTarget-(code+uint32_t(bytes.size())+4));emit({0x89,0x46,0x04,0x83,0xc6,0x08});}
    emit({0x8b,0xb4,0x24});word(408);emit({0x81,0xc6});word(804);
    emit({0x8b,0x06,0x8b,0x4e,0x04,0x3b,0xc1,0x7f,0x02,0x8b,0xc1,0x0f,0xaf,0x46,0x04,0x89,0x46,0x14,
        0x03,0x46,0x04,0x89,0x46,0x18,0x2b,0x46,0x04,0x89,0x46,0x1c,0x81,0xc4});word(400);emit({0x5e,0xc3});
    std::memcpy(ptr(code,bytes.size()),bytes.data(),bytes.size());std::memset(ptr(data,840),0xa5,840);
    generatedTestActive=true;generatedTestCalls=0;
    try{
        for(auto values:{std::array<int32_t,2>{-4,5},std::array<int32_t,2>{-2,-5},std::array<int32_t,2>{INT32_MAX,2}}){
            write32(data+804,uint32_t(values[0]));write32(data+808,uint32_t(values[1]));
            uint32_t expected=uint32_t(std::max(values[0],values[1]))*uint32_t(values[1]);
            if(callGuest(code,{data},4)!=expected||read32(data+824)!=expected||read32(data+828)!=expected+uint32_t(values[1])||read32(data+832)!=expected||read32(data+836)!=0xa5a5a5a5u)
                throw GuestStop("Generated callback long routine/signed clamp failed");
        }
        if(generatedTestCalls!=300)throw GuestStop("Generated callback call count failed");
    }catch(...){generatedTestActive=false;heaps->free(GuestHeaps::process,code);heaps->free(GuestHeaps::process,data);throw;}
    generatedTestActive=false;heaps->free(GuestHeaps::process,code);heaps->free(GuestHeaps::process,data);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Generated callbacks passed 300 calls, long context reload, signed clamps, 32-bit multiply/add/subtract, stack cleanup and guards");
}
} // namespace
#include "model_file.inc"
// QueryPerformanceCounter for native code (src/runtime/native_math.c: sub_0043BE50), with the busy-wait
// detection of the import.
extern "C" uint64_t nfsQpcNow(){return qpcRead();}

#ifdef FO2_D3DX_LIFTED
extern "C" const recomp_dispatch_entry_t d3dx_recomp_dispatch_table[];
extern "C" const uint32_t d3dx_recomp_dispatch_count;
#endif
namespace {
// Every indirect call and virtual method resolves its target here, so use an
// open-addressing table (built once, read-only afterwards) instead of a binary
// search over ~28k entries with a cache miss per step.
struct DispatchHash {
    static constexpr uint32_t slots=1u<<17;   // FlatOut2.exe + d3dx9_30.dll
    std::unique_ptr<uint32_t[]> keys{new uint32_t[slots]()};
    std::unique_ptr<recomp_func_t[]> funcs{new recomp_func_t[slots]()};
    static uint32_t slot(uint32_t va){return (va*0x9e3779b1u)>>15;}
    void add(const recomp_dispatch_entry_t* table,uint32_t count){
        for(uint32_t i=0;i<count;++i){
            uint32_t va=table[i].address,s=slot(va);
            if(va-0x7c000000u<0x04000000u)throw GuestStop("Lifted function overlaps reserved native dispatch stubs");
            while(keys[s])s=(s+1)&(slots-1);
            keys[s]=va;funcs[s]=table[i].func;
        }
    }
    DispatchHash(){
        static_assert(slots>2*(27742+1531),"dispatch hash load factor");
        add(recomp_dispatch_table,recomp_dispatch_count);
#ifdef FO2_D3DX_LIFTED
        add(d3dx_recomp_dispatch_table,d3dx_recomp_dispatch_count);
#endif
        uint32_t used=0;for(uint32_t i=0;i<slots;++i)used+=keys[i]!=0;
        if(used>slots/2)throw GuestStop("Dispatch hash over half full: "+std::to_string(used));
    }
    recomp_func_t find(uint32_t va)const{
        if(!va)return nullptr;
        for(uint32_t s=slot(va);keys[s];s=(s+1)&(slots-1))if(keys[s]==va)return funcs[s];
        return nullptr;
    }
};
}
extern "C" recomp_func_t recomp_lookup(uint32_t va) {
    // Sound/input/D3D COM and import stubs resolve in recomp_lookup_import.
    // Avoid an always-failing hash probe on every native method call. The
    // table constructor checks that no lifted module occupies this range.
    if(va-0x7c000000u<0x04000000u)return nullptr;
    static const DispatchHash hash;
    return hash.find(va);
}
// Parallel guest threads: runtime functions reached from lifted code run under the machine. The lookup
// takes it and returns this trampoline, which runs the function and releases it (the lookup's side
// effects -- method tokens, dynamic thunk address -- stay protected until the function has used them).
thread_local recomp_func_t pendingRuntimeCall=nullptr;
void lockedRuntimeTrampoline(){
    recomp_func_t fn=pendingRuntimeCall;
    try{fn();}catch(...){machine.unlock();throw;}
    machine.unlock();
}
recomp_func_t lookupManualUnlocked(uint32_t va){
    if(timerTestActive&&va==timerTestAddress)return timerTestCallback;
    if(generatedTestActive&&va==generatedTestTarget)return generatedTestCallback;
    if(GuestHeaps::containsThunkAddress(va)&&memory&&memory->readable(va,5)&&read32(va)==0x24748b56u&&*static_cast<const uint8_t*>(ptr(va+4,1))==8){
        dynamicThunkAddress=va;return dynamicThunk;
    }
    return nfs_override_lookup(va);
}
extern "C" recomp_func_t recomp_lookup_manual(uint32_t va) {
    // Threads that take turns hold the machine already (taking it again would leave the handler's own
    // yields unable to release it): only free-running threads go through the trampoline.
    if(!parallelGuest||!freeRunning)return lookupManualUnlocked(va);
    // Cheap rejection first: most indirect calls are lifted functions or imports.
    const bool arena=GuestHeaps::containsThunkAddress(va);
    if(arena&&!timerTestActive&&!generatedTestActive){
        // Generated callbacks in the guest heap: dynamicThunk interprets them and needs no machine (it
        // reads guest memory and calls lifted code). Only "is this page committed" reads the page map,
        // so remember per thread the 64 KB blocks already checked (heap arenas stay committed).
        static thread_local uint32_t checkedBlocks[64]={};
        const uint32_t block=(va>>16)|0x80000000u;uint32_t& slot=checkedBlocks[(va>>16)&63];
        if(slot!=block){
            machine.lock();bool ok;
            try{ok=memory&&memory->readable(va,5);}catch(...){machine.unlock();throw;}
            machine.unlock();
            if(!ok)return nullptr;
            slot=block;
        }
        if(read32(va)==0x24748b56u&&*static_cast<const uint8_t*>(ptr(va+4,1))==8){dynamicThunkAddress=va;return dynamicThunk;}
        return nullptr;
    }
    if(!arena&&!timerTestActive&&!generatedTestActive&&!nfs_override_lookup(va))return nullptr;
    machine.lock();
    recomp_func_t fn;
    try{fn=lookupManualUnlocked(va);}catch(...){machine.unlock();throw;}
    if(!fn){machine.unlock();return nullptr;}
    pendingRuntimeCall=fn;return lockedRuntimeTrampoline;
}
recomp_func_t lookupImportLocked(uint32_t va);
std::unordered_map<uint32_t,uint64_t> freeLockedCalls;
std::mutex freeLockedMutex;
std::string importName(uint32_t va);
extern "C" void nfsReportFreeLockedCalls(unsigned frames){
    std::vector<std::pair<uint64_t,uint32_t>> v;
    {std::lock_guard<std::mutex> l(freeLockedMutex);for(auto& e:freeLockedCalls)v.push_back({e.second,e.first});freeLockedCalls.clear();}
    std::sort(v.rbegin(),v.rend());
    std::string line="[NFSU2 WAIT] sound thread runtime calls needing the machine (per frame):";
    char buf[96];for(size_t i=0;i<v.size()&&i<10;++i){std::snprintf(buf,sizeof buf," %s=%.1f",importName(v[i].second).c_str(),double(v[i].first)/frames);line+=buf;}
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","%s",line.c_str());
}
std::string importName(uint32_t va){
    if(va>=importBase&&!((va-importBase)%16)){uint32_t i=(va-importBase)/16;if(i<imports.size())return imports[i].name;}
    char b[32];std::snprintf(b,sizeof b,"%08x",va);return b;
}
extern "C" recomp_func_t recomp_lookup_import(uint32_t va) {
    if(!parallelGuest||!freeRunning)return lookupImportLocked(va);
#ifdef FO2_D3DX_LIFTED
    // D3D9: queued calls need no machine; d3dDispatch takes it only for synchronous calls.
    if(va>=0x7e001000u&&va<0x7e010000u&&!(va%16)){d3dToken=va;return d3dDispatch;}
#endif
    // DirectSound buffer methods (GetStatus, GetCurrentPosition, Lock, Unlock, ...): soundStateMutex, no machine.
    // QueryInterface/AddRef/Release and the DirectSound object itself allocate guest memory: machine.
    if(va>=soundMethodBase+0x2000&&va<soundMethodBase+0x3000&&!(va%16)&&((va-soundMethodBase-0x2000)/16)>2){soundToken=va;return soundDispatch;}
    if(va>=importBase&&!((va-importBase)%16)){
        uint32_t index=(va-importBase)/16;
        if(index<imports.size()&&imports[index].freeFunction){lastImport=va;return imports[index].freeFunction;}
        if(index<imports.size()&&imports[index].lockFree){lastImport=va;++imports[index].calls;return imports[index].function;}
    }
    machine.lock();
    {std::lock_guard<std::mutex> l(freeLockedMutex);++freeLockedCalls[va];}  // diagnostics: which runtime calls make free threads take the machine
    recomp_func_t fn;
    try{fn=lookupImportLocked(va);}catch(...){machine.unlock();throw;}
    if(!fn){machine.unlock();return nullptr;}
    pendingRuntimeCall=fn;return lockedRuntimeTrampoline;
}
recomp_func_t lookupImportLocked(uint32_t va) {
    checkGuestProgress();
    if(va>=soundMethodBase+0x1000&&va<soundMethodBase+0x3000&&!(va%16)){soundToken=va;return soundDispatch;}
    if(va>=inputMethodBase+0x1000&&va<inputMethodBase+0x5000&&!(va%16)){inputToken=va;return inputDispatch;}  // kinds 1-4: DirectInput, keyboard, mouse, gamepad
#ifdef FO2_D3DX_LIFTED
    if(va>=0x7e001000u&&va<0x7e010000u&&!(va%16)){d3dToken=va;return d3dDispatch;}
#endif
    if (va<importBase || (va-importBase)%16) return nullptr;
    uint32_t index=(va-importBase)/16;
    if (index>=imports.size()) return nullptr;
    lastImport=va;
    if(++imports[index].calls<=3)
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest import %s from %08x",imports[index].name.c_str(),g_cur_func);
    return imports[index].function;
}
extern "C" void recomp_unresolved(const char* kind,uint32_t va,uint32_t from) {
    if(from==NFS_VA(0x00725270)&&memory){   // the audio callback dispatcher
        uint32_t node=read32(0x8b446c);
        for(unsigned i=0;i<12&&node&&memory->readable(node,16);++i){
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Audio callback node=%08x next=%08x prev=%08x function=%08x data=%08x",node,read32(node),read32(node+4),read32(node+8),read32(node+12));
            node=read32(node);
        }
        if(memory->readable(va,24)){
            auto bytes=static_cast<const uint8_t*>(ptr(va,24));
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Unlifted callback bytes %08x: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x",va,
                bytes[0],bytes[1],bytes[2],bytes[3],bytes[4],bytes[5],bytes[6],bytes[7],bytes[8],bytes[9],bytes[10],bytes[11],bytes[12],bytes[13],bytes[14],bytes[15]);
            if(memory->readable(va,512))for(unsigned part=0;part<8;++part){
                std::ostringstream dump;for(unsigned i=part*64;i<(part+1)*64;++i)dump<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(bytes[i]);
                NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Unlifted callback %03x: %s",part*64,dump.str().c_str());
            }
        }
    }
    throw GuestStop(std::string(kind)+" unresolved "+hex(va)+" from "+hex(from));
}
extern "C" void recomp_unimpl(uint32_t va,const char* what) {
    throw GuestStop("Instruction unsupported at "+hex(va)+": "+what);
}
extern "C" void recomp_dump_trace(const char*) {}
std::array<AndroidRenderMode,6> guestRenderModes{};
bool firstGameResolution=true;
void configureAndroidResolutionModes(){
    guestRenderModes=androidRenderModes(displayWidth.load(),displayHeight.load(),renderWidth.load(),renderHeight.load());
    const uint32_t labels[]={0x78fa1c,0x78fa14,0x78fa08,0x78f9fc,0x78f9f0,0x78f9e4};
    const char* original[]={"640x480","800x600","1024x768","1280x960","1280x1024","1600x1200"};
    for(unsigned i=0;i<6;++i){
        uint32_t capacity=i<2?8:12;
        if(std::strcmp(static_cast<const char*>(ptr(labels[i],capacity)),original[i]))throw GuestStop("Unexpected original resolution label");
        std::memset(ptr(labels[i],capacity),0,capacity);
        if(i<4)std::snprintf(static_cast<char*>(ptr(labels[i],capacity)),capacity,"%u%%",(i+1)*25);
        else std::snprintf(static_cast<char*>(ptr(labels[i],capacity)),capacity,"%ux%u",guestRenderModes[i].width,guestRenderModes[i].height);
        write32(0x800538+i*4,guestRenderModes[i].width);write32(0x800550+i*4,guestRenderModes[i].height);
    }
    write32(0x870d1c,5);
}
extern "C" int nfs_android_resolution(){
#if defined(NFS_R36S)
    return 0;
#else
    uint32_t width=renderWidth.load(),height=renderHeight.load();if(!width||!height)return 0;
    if(firstGameResolution){write32(0x870d1c,5);firstGameResolution=false;}
    uint32_t index=read32(0x870d1c);if(index>=guestRenderModes.size())throw GuestStop("Invalid Android resolution index");
    width=guestRenderModes[index].width;height=guestRenderModes[index].height;
    if(!memory->writable(arg(0),4)||!memory->writable(arg(1),4)){
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","nfs_android_resolution: non-writable outputs (arg0=0x%08x, arg1=0x%08x)",arg(0),arg(1));
        return 0;
    }
    const uint32_t w=arg(0),h=arg(1);
    write32(w,width);write32(h,height);ret(w,2);g_ecx=h;nfs_widescreen_set_resolution(width,height);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest render resolution %ux%u slot=%u via original selector",width,height,index);
    return 1;
#endif
}

#ifdef FO2_IOS
void setGuestSaveDirectory(const std::string& directory) {
    hostSaveRoot = fo2fs::canonical(directory);
}
#endif

std::string connectGuestRuntime(const char* executable, bool checkOnly) {
    std::unique_lock<MachineMutex> guard(machine);machineLease=&guard;
    if (memory) return "Runtime guest ya inicializado";
    State original; original.save();
    try {
        stopRequested=false;
        // Interactive sessions (Android, R36S, Desktop) stop through player exit or signal cancellation.
        // Optional timeout can be enforced if NFSU2_BOOT_TIMEOUT is explicitly set in seconds (e.g. for CI/benchmarking).
        const char* timeoutEnv = std::getenv("NFSU2_BOOT_TIMEOUT");
        if (timeoutEnv && *timeoutEnv) {
            int seconds = std::atoi(timeoutEnv);
            bootDeadline = (seconds > 0) ? (std::chrono::steady_clock::now() + std::chrono::seconds(seconds))
                                         : std::chrono::steady_clock::time_point::max();
        } else {
            bootDeadline = std::chrono::steady_clock::time_point::max();
        }
        recomp_yield_hook=checkGuestProgress;
        memory=std::make_unique<GuestMemory>();
        hostGameRoot=std::string(executable); hostGameRoot=hostGameRoot.substr(0,hostGameRoot.find_last_of('/'));
        g_mem_base=reinterpret_cast<ptrdiff_t>(memory->base());
        testGuestHeaps(*memory);
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest heaps passed ownership, realloc preservation, zero tail, in-place failure and reuse checks");
        heaps=std::make_unique<GuestHeaps>(*memory);
#if defined(FO2_RENDER_HOST)
        fo2guest::configureSessionMemory(memory->base(),allocate,freeD3DGuest);
#endif
        loadImage(executable);
        // The host can poll pause controls before the lifted guest starts.
        guestImageMapped.store(true, std::memory_order_release);
        if(guestWidescreen){
            nfs_widescreen_init(hostGameRoot.c_str());
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Widescreen: %d HUD offsets loaded",nfs_widescreen_hud_entries());
        }else NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Widescreen disabled: original 4:3 geometry");
        // (NFSU2 rewrote its own resolution table here; FlatOut 2 reads its mode from device.cfg.)
        memory->commit(stackBase,stackSize); memory->commit(tib,0x1000);
        State fresh; fresh.esp=stackBase+stackSize-64; fresh.fs=tib; fresh.load();
        write32(tib,0xffffffff); write32(tib+4,stackBase+stackSize); write32(tib+8,stackBase); write32(tib+0x18,tib);
        initializeStaticTLS(tib);
        testStaticTLS(tib);
        testGuestScheduling();
        testGuestInput();
        testGuestSoundCaps();
        // These call the guest's own imports by name: a test whose import FlatOut2.exe does not have is skipped.
        for (auto test : {testGuestTimers, testGuestFileTime, testGuestCriticalSections}) {
            try { test(); }
            catch (const GuestStop& stop) {
                if (std::string(stop.what()).find("import unavailable") == std::string::npos) throw;
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Self-test skipped: %s",stop.what());
            }
        }
        testGeneratedCallbacks();
        testGuestWindowDestruction();
#if 0   // NFSU2's GetRacingResolution self-test
        if(renderWidth.load()&&renderHeight.load()){
            uint32_t outputs=allocate(12);write32(outputs+8,0xdeadbeef);
            callGuest(NFS_VA(0x005BF2E0),{outputs,outputs+4});
            if(read32(outputs)!=renderWidth.load()||read32(outputs+4)!=renderHeight.load()||read32(outputs+8)!=0xdeadbeef)throw GuestStop("Guest resolution ABI failed");
            for(uint32_t i=0;i<6;++i){write32(0x870d1c,i);callGuest(NFS_VA(0x005BF2E0),{outputs,outputs+4});
                if(read32(outputs)!=guestRenderModes[i].width||read32(outputs+4)!=guestRenderModes[i].height||read32(outputs+8)!=0xdeadbeef)throw GuestStop("Guest resolution slot/guard check failed");}
            write32(0x870d1c,5);firstGameResolution=true;
            heaps->free(GuestHeaps::process,outputs);
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Guest resolution outputs, guard and stdcall stack passed");
        }
#endif
        fresh.load();
#if defined(FO2_PACKED_ASSETS)
        gameMaterials.clear();
#endif
        bindGuestModuleImports();
#if defined(FO2_PACKED_ASSETS)
#ifdef FO2_D3DX_LIFTED
        if (checkOnly || std::getenv("FO2_VERIFY_PACKED_SURFACES")) {
            if (!loadGuestModule("d3dx9_30.dll"))
                throw GuestStop("The compiler and reference tests require d3dx9_30.dll");
        }
        if (std::getenv("FO2_D3DX_TRACE")) {
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 D3DX","host imports, module=%x",guestModuleHandle("d3dx9_30.dll"));
        }
#else
        if (std::getenv("FO2_VERIFY_PACKED_SURFACES") || std::getenv("FO2_BUILD_EFFECTS"))
            throw GuestStop("Use the -effects executable for reference checks and material compilation");
#endif
#endif
        if (checkOnly) {
            testGuestSocketAddresses();
            testGuestSocketSelect();
            testLiftedD3DXCompiler();
#if defined(FO2_PACKED_ASSETS) && defined(FO2_D3DX_LIFTED)
            if (const char* dir=std::getenv("FO2_BUILD_EFFECTS")) buildGameEffects(dir);
#endif
            testPausedRaceRendering();
            testOffcameraLiftedScope();
#ifndef FO2_IOS
            testSceneAiLifted();
#endif
            joinGuestThreads(guard);machineLease=nullptr;shutdownGuestSound();
#if defined(FO2_RENDER_HOST)
            fo2guest::shutdownSession();
#endif
            original.load();
            return "Runtime check passed";
        }
        // Restore a clean CPU state before executing the real CRT entry.
        fresh.load();
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Entering actual lifted CRT entry %08x",entry);
#if defined(NFS_PARALLEL_GUEST)
        {
            const char* e=std::getenv("NFSU2_PARALLEL_GUEST");
            if(!(e&&e[0]=='0')){
                // Imports that touch only the calling thread's state or a clock run without the machine.
                static const char* lockFree[]={"!GetLastError","!SetLastError","!TlsGetValue","!TlsSetValue","!GetCurrentThreadId",
                    "!GetTickCount","!timeGetTime","!QueryPerformanceCounter","!QueryPerformanceFrequency"};
                unsigned marked=0;
                for(auto& import:imports)for(const char* suffix:lockFree){
                    const size_t n=std::strlen(suffix);
                    if(import.name.size()>=n&&import.name.compare(import.name.size()-n,n,suffix)==0){import.lockFree=true;++marked;}
                }
                // Mutexes and Sleep: their own locking / no shared state (guest_threads.inc). Free threads only.
                for(auto& import:imports){
                    auto ends=[&](const char* suffix){const size_t n=std::strlen(suffix);return import.name.size()>=n&&import.name.compare(import.name.size()-n,n,suffix)==0;};
                    if(ends("!WaitForSingleObject"))import.freeFunction=waitSingleFree;
                    else if(ends("!ReleaseMutex"))import.freeFunction=releaseMutex;
                    else if(ends("!Sleep"))import.freeFunction=sleepShim;
                    else if(ends("!EnterCriticalSection"))import.freeFunction=enterCritical;
                    else if(ends("!LeaveCriticalSection"))import.freeFunction=leaveCritical;
                    if(import.freeFunction)++marked;
                }
                const char* list=std::getenv("NFSU2_PARALLEL_THREADS");std::string entries=list?list:NFS_SOUND_THREAD_ENTRY;
                for(size_t at=0;at<entries.size();){size_t end=entries.find_first_of(",; ",at);if(end==std::string::npos)end=entries.size();
                    if(end>at)freeThreadEntries.push_back(static_cast<uint32_t>(std::strtoul(entries.substr(at,end-at).c_str(),nullptr,16)));at=end+1;}
                parallelGuest=true;
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Parallel guest threads enabled (%u lock-free imports; NFSU2_PARALLEL_GUEST=0 disables)",marked);
            }
        }
#endif
        uint32_t result=callGuest(entry,{});
        joinGuestThreads(guard);machineLease=nullptr;shutdownGuestSound();
#if defined(FO2_RENDER_HOST)
        fo2guest::shutdownSession();
#endif
        original.load();
        return "Entrada guest terminada: "+std::to_string(result);
    } catch (const std::exception& e) {
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","Guest integration boundary: %s",e.what());
        joinGuestThreads(guard);machineLease=nullptr;shutdownGuestSound();
#if defined(FO2_RENDER_HOST)
        fo2guest::shutdownSession();
#endif
        original.load();
        return std::string("Arranque guest detenido: ")+e.what();
    }
}
void requestGuestRuntimeStop() {stopRequested=true;}
void flushGuestFiles(){
    std::unique_lock<MachineMutex> lock(machine);
    for(auto& entry:fileHandles){
        const int flags=::fcntl(entry.second,F_GETFL);
        if(flags>=0&&(flags&O_ACCMODE)!=O_RDONLY)::fsync(entry.second);
    }
}
// Quitting (Select+Start, the window closing): wait until the game has no file open for writing (a save or
// profile being written), at most timeoutMs, then fsync whatever is open and sync the whole card. The guest
// is held at a runtime call while the handles are inspected (machine lock), so no write is half done; ending
// the process in the middle of a save, without a flush, is what left saves and card filesystems damaged.
void quiesceGuestFilesForExit(int timeoutMs){
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(timeoutMs);
    int writable=-1;
    for(;;){
        {
            std::unique_lock<MachineMutex> lock(machine);
            writable=0;
            for(auto& entry:fileHandles){
                const int fl=::fcntl(entry.second,F_GETFL);
                if(fl>=0&&(fl&O_ACCMODE)!=O_RDONLY)++writable;
            }
            if(!writable||std::chrono::steady_clock::now()>=deadline){
                for(auto& entry:fileHandles)::fsync(entry.second);
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    ::sync();
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Exit: files flushed (%d still open for writing), card synced",writable);
}
void setGuestPaused(bool paused) {guestPaused=paused;}
bool guestDrivingControls() {return inputDrivingMode.load();}
extern "C" int nfsGuestDriving(){return inputDrivingMode.load()?1:0;}
#ifdef FO2_IOS
void fo2SuspendGuestAudio(bool suspended) {
    std::lock_guard<std::mutex> lock(sdlAudioOutputMutex);
    if (sdlAudioSuspended == suspended) return;
    sdlAudioSuspended = suspended;
    sdlAudioRetry = {};
    if (suspended && s_sdlAudioDevice) {
        closeSDLAudioOutput();
        std::printf("[FO2 IOS AUDIO] output closed\n");
    }
}
void fo2ServiceGuestAudio() {
    std::lock_guard<std::mutex> lock(sdlAudioOutputMutex);
    if (!sdlAudioWanted || sdlAudioSuspended || s_sdlAudioDevice ||
        std::chrono::steady_clock::now() < sdlAudioRetry) return;
    if (openSDLAudioOutput()) {
        std::printf("[FO2 IOS AUDIO] output opened device=%u\n", unsigned(s_sdlAudioDevice));
    } else {
        // UIKit can be active before the system grants a playback session.
        sdlAudioRetry = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    }
}
static std::atomic<int64_t> lastStuntSkipPromptNs{0};
static std::atomic<int64_t> lastStuntFlightHudNs{0};
static constexpr int64_t stuntHudFreshnessNs = 250'000'000;
static int64_t stuntHudTimeNs() {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}
#endif
// FO2_CPUID_EDX_OFF=<hex>: CPUID leaf 1 EDX bits the guest does not see (26 = SSE2: its video decoder then
// takes another IDCT path). g_cpuid_edx1 is the lifted code's mask (recomp_types.h, constant-initialized).
extern "C" uint32_t g_cpuid_edx1;
static const int cpuidMaskInit=[]{
    if(const char* e=std::getenv("FO2_CPUID_EDX_OFF"))g_cpuid_edx1&=~uint32_t(std::strtoul(e,nullptr,16));
    return 0;}();
// config/hooks.txt: 0x56C850 is FlatOut 2's physics step, which runs only while a race is on (not in the menus,
// nor in the race's pause menu). The pad's buttons mean different keys there (host/sdl_gamepad.h).
std::atomic<int64_t> lastRacePhysics{0};
// The game installs this pointer at 0x47067B and clears it at 0x470743.
static constexpr uint32_t raceManagerSlot=0x00696dc8u;
static std::atomic<uint32_t> lastSteppedRaceManager{0};
static std::atomic<uint32_t> raceRule{0};
extern "C" int fo2_video_available(void);      // native/fo2_video.c
extern "C" void fo2_video_close(uint32_t player);
static uint32_t fo2ModeWidth=0,fo2ModeHeight=0;   // the adapter mode being filtered (recomp_hook, 0x5B06FA / 0x5B0716)
extern "C" { uint32_t g_recomp_skip_function=0; } // a skippable function returns at once after its hook (config/skippable.txt)
// A fourth chase camera, closer and higher than camera 1 of the same car (FO2_CAM4=0 disables). 0x524260 feeds Lua a
// script 512 bytes at a time; at 0x524276 eax is the count just read and esi the buffer. A car's camera.ini starts with
// "Cameras=" and has five cameras (the other camera files have another count); at its end this text is read as more of
// the file. Only the language itself is used: the game does not open every Lua library.
#include "test_scene_runtime.inc"
static fo2test::WaterLevelScript waterLevelScript([]{const char* level=std::getenv("FO2_TEST_LEVEL");return level&&std::string(level)=="water-canal";}());
static auto autoRaceMenuScript=[] {
    const char* level=std::getenv("FO2_TEST_LEVEL");
    const std::string_view name=level ? level : "";
    const bool forest=name=="timberlands",derby=name=="water-derby";
    return fo2test::AutoRaceMenuScript(!fo2SceneMode() && (forest || derby || name=="water-canal"),derby,forest);
}();
static std::atomic<bool> waterLevelInjectedReady{false};
bool fo2TestLevelInjected(){return waterLevelInjectedReady.load(std::memory_order_acquire);}
static void fo2TestLevelRead(){
    const uint32_t count=g_eax,buffer=g_esi;
    if(count>512)return;
#ifdef FO2_GLES2
    static const bool forest=std::getenv("FO2_DIRECT_FOREST")!=nullptr;
    if(forest){
        static fo2test::SceneScript script(fo2test::forestBoot);
        auto chunk=script.read(buffer,std::string_view(count?static_cast<const char*>(ptr(buffer,count)):"",count));
        if(!chunk.empty()){
            std::memcpy(ptr(buffer,chunk.size()),chunk.data(),chunk.size());
            g_eax=chunk.size();
            if(script.injected()) std::puts("[FO2 FOREST] main.bed callback installed");
        }
        return;
    }
#endif
    if(fo2SceneMode()||fo2StuntSceneMode()){
      fo2SceneLoad();
      auto& script=fo2StuntSceneMode()?fo2StuntFrontend():*fo2SceneScript;
      auto scene=script.read(buffer,std::string_view(count?static_cast<const char*>(ptr(buffer,count)):"",count));
      if(!scene.empty()){std::memcpy(ptr(buffer,scene.size()),scene.data(),scene.size());g_eax=scene.size();
        std::puts("[FO2 SCENE] Isolated profile/race or start-grid script appended");}return;
    }
    auto extra=waterLevelScript.read(buffer,std::string_view(count?static_cast<const char*>(ptr(buffer,count)):"",count));
    waterLevelInjectedReady.store(waterLevelScript.injected(),std::memory_order_release);
    if(!extra.empty()){std::memcpy(ptr(buffer,extra.size()),extra.data(),extra.size());g_eax=extra.size();
      std::printf("[FO2 SCENARIO] Water Canal 1 installed into the isolated first race slot\n");}
    auto menu=autoRaceMenuScript.read(buffer,std::string_view(g_eax?static_cast<const char*>(ptr(buffer,g_eax)):"",g_eax));
    if(!menu.empty()){std::memcpy(ptr(buffer,menu.size()),menu.data(),menu.size());g_eax=menu.size();
      std::puts("[FO2 SCENARIO] Direct single-race startup installed (FO2_TEST_LEVEL); Career selection disabled");}
}
static constexpr uint32_t openSpySelectPC = 4607880, openSpySelectZoom = 4607881;
// The game hashes its data at startup. Keep both of GameSpy's checksum
// representations when the menu recreates the instance to change catalogs.
static void fo2TransferOpenSpyChecksum(bool restore) {
    constexpr uint32_t digestSlot = 0x008D7800u, textSlot = 0x008D77FCu;
    static std::array<uint8_t, 20> digest{};
    static std::array<char, 41> text{};
    static bool saved = false;
    const uint32_t digestAddress = read32(digestSlot);
    const uint32_t textAddress = read32(textSlot);
    if (!digestAddress || !textAddress || (restore && !saved)) return;
    void* guestDigest = ptr(digestAddress, digest.size());
    void* guestText = ptr(textAddress, text.size());
    if (restore) {
        std::memcpy(guestDigest, digest.data(), digest.size());
        std::memcpy(guestText, text.data(), text.size());
#ifdef __APPLE__
        net::joinLog("data-checksum restored after GameSpy recreation");
#endif
    } else {
        std::memcpy(digest.data(), guestDigest, digest.size());
        std::memcpy(text.data(), guestText, text.size());
        saved = true;
    }
}

static constexpr char openSpyPC[] = "flatout2pc", openSpyZoom[] = "flatout2zp";
static_assert(sizeof openSpyPC == sizeof openSpyZoom);

static void* fo2OpenSpyGameId() {
    // The guest's GameSpy services share this game-name string.
    constexpr uint32_t gameIdAddress = 0x00677530u;
    if (imageSize < gameIdAddress - imageBase + sizeof openSpyPC) return nullptr;
    void* gameId = ptr(gameIdAddress, sizeof openSpyPC);
    if (std::memcmp(gameId, openSpyPC, sizeof openSpyPC) == 0 ||
        std::memcmp(gameId, openSpyZoom, sizeof openSpyZoom) == 0)
        return gameId;
    return nullptr;
}

static void fo2SelectOpenSpyCatalog(bool zoom) {
    void* gameId = fo2OpenSpyGameId();
    if (!gameId) return;
    const char* selected = zoom ? openSpyZoom : openSpyPC;
    std::memcpy(gameId, selected, sizeof openSpyPC);
#ifdef __APPLE__
    net::joinLog("catalog=%s", selected);
#endif
}

static bool fo2OnlineEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("FO2_ONLINE");
        return !value || value[0] != '0';
    }();
    return enabled;
}

static std::string fo2MultiplayerMenu() {
    if (!fo2OnlineEnabled()) {
        std::puts("[FO2] online play off (FO2_ONLINE=0)");
        return R"lua(
if PC and menu_multiplayer then
  local create = menu_multiplayer.create
  function menu_multiplayer.create(self)
    create(self)
    table.remove(self.items, 2)
  end
end
)lua";
    }
    // The guest uses a UTF-16 byte string for literal menu captions.
    std::u16string_view online = u"Online";
    switch (guestUserLanguageID & 0x3ff) {
        case 0x05: online = u"Hra online"; break;
        case 0x0a: online = u"En línea"; break;
        case 0x0c: online = u"En ligne"; break;
        case 0x0e: online = u"Online játék"; break;
        case 0x15: online = u"Gra online"; break;
        case 0x19: online = u"Онлайн"; break;
        case 0x1e: online = u"在线"; break;
        case 0x1f: online = u"線上"; break;
        // English, German and Italian use “Online”.
    }
    std::string script = "\nlocal online = \"";
    for (char16_t unit : online) {
        char escaped[9];
        std::snprintf(escaped, sizeof escaped, "\\%03u\\%03u", unsigned(unit & 0xff), unsigned(unit >> 8));
        script += escaped;
    }
    script += R"lua("
if PC and menu_multiplayer then
  local create = menu_multiplayer.create
  local activeCatalog = nil
  local function enterOnline(catalog, original)
    if activeCatalog ~= catalog then
      if GameSpy.HasInstance() then GameSpy.DeleteInstance() end
      GetPaletteColor(catalog)
      activeCatalog = catalog
    end
    original()
  end
  function menu_multiplayer.create(self)
    create(self)
    local original = self.items[2][2]
    self.items[2][1] = online .. ConvertToWString(" (PC)")
    self.items[2][2] = function() enterOnline(4607880, original) end
    table.insert(self.items, 3, MENUITEM(online .. ConvertToWString(" (Zoom Platform)"),
      function() enterOnline(4607881, original) end, ICON(self,"icon_online")))
  end
end
)lua";
    return script;
}

#ifdef FO2_IOS
// The Lua callback carries an iOS request through the numeric GetPaletteColor
// binding. Its argument is narrowed to float before conversion to an index,
// so use an integer representable exactly in binary32. The hook consumes the
// reserved argument before the array lookup.
static constexpr uint32_t touchLayoutPaletteRequest = 4607794;
static constexpr uint32_t lobbyChatOn = 4607795, lobbyChatOff = 4607796, lobbyChatPoll = 4607797;
static constexpr uint32_t lobbyChatFirstUnit = 4607800, lobbyChatMaxUnits = 79;
static std::mutex openSpyChecksumMutex;
static std::array<uint8_t, 20> openSpyDigest{};
static std::array<char, 2 * openSpyDigest.size() + 1> openSpyChecksum{};
static void fo2StoreOpenSpyDataChecksum() {
    // The guest computed this SHA-1 over its original game data. Keep the
    // text form used by both discovery and QR independently of the guest's
    // working buffer, which returned corrupt bytes in Simulator traces.
    constexpr char hexDigits[] = "0123456789abcdef";
    std::lock_guard lock(openSpyChecksumMutex);
    std::memcpy(openSpyDigest.data(), ptr(g_eax,openSpyDigest.size()), openSpyDigest.size());
    for (size_t i = 0; i < openSpyDigest.size(); ++i) {
        openSpyChecksum[2 * i] = hexDigits[openSpyDigest[i] >> 4];
        openSpyChecksum[2 * i + 1] = hexDigits[openSpyDigest[i] & 0x0f];
    }
    net::joinLog("data-checksum=%s", openSpyChecksum.data());
}

static void fo2RestorePeerDataChecksum() {
    std::lock_guard lock(openSpyChecksumMutex);
    if (!openSpyChecksum.front()) return;
    const uint8_t key = *static_cast<const uint8_t*>(ptr(0x00698764u,1));
    auto* digest = static_cast<uint8_t*>(ptr(read32(0x008D7800u),openSpyDigest.size()));
    for (size_t i = 0; i < openSpyDigest.size(); ++i) digest[i] = openSpyDigest[i] ^ key;
}


static std::atomic<bool> touchLayoutRequested{false};
static std::atomic<bool> lobbyChatAvailable{false};
static std::mutex lobbyChatMutex;
static std::vector<uint32_t> lobbyChatPending;
static thread_local std::vector<uint32_t> lobbyChatLine;
static thread_local int lobbyChatPollColor = -1;
bool fo2TakeTouchLayoutRequest() {
    return touchLayoutRequested.exchange(false, std::memory_order_relaxed);
}
bool fo2LobbyChatAvailable() { return lobbyChatAvailable.load(std::memory_order_relaxed); }
void fo2SubmitLobbyChat(std::vector<uint32_t> characters) {
    std::lock_guard lock(lobbyChatMutex);
    if (fo2LobbyChatAvailable()) lobbyChatPending = std::move(characters);
}
#endif
static void fo2MenuScriptRead() {
#ifdef FO2_IOS
    static constexpr std::string_view options = R"lua(
if PC then
  local create = menu_options.create
  function menu_options.create(self)
    create(self)
    table.insert(self.defaultitems, MENUITEM(ConvertToWString("Touch Layout"),
      function() GetPaletteColor(4607794) end, ICON(self,"icon_controller_options")))
  end
end
)lua";
    static constexpr std::string_view lobby = R"lua(
if PC and menu_multiplayer_lobby and SetLobbyHelpButtons then
  local menu = menu_multiplayer_lobby
  local init, deinit, update = menu.init, menu.deinit, menu.update
  function menu.init(self)
    init(self)
    GetPaletteColor(4607795)
  end
  function menu.deinit(self)
    GetPaletteColor(4607796)
    deinit(self)
  end
  function menu.update(self, time)
    update(self, time)
    if (Mode ~= LOBBY and Mode ~= CHAT) or Exiting or LeavingLobby or SessionError
        or GUI:IsMenuAnimating() then return end
    local length = GetPaletteColor(4607797)[1]
    if length == 0 then return end
    local units = {}
    for i = 1, length do
      local unit = GetPaletteColor(4607799 + i)
      units[i] = string.char(unit[1], unit[2])
    end
    local line = table.concat(units) .. string.char(0, 0)
    Session:GetTextChat():AddLocalLine(line, Session:GetLocalPlayer(1).UId)
  end
end
)lua";
#endif
    static thread_local uint32_t scriptBuffer = 0, scriptFile = 0;
    static const std::string multiplayer = fo2MultiplayerMenu();
    static thread_local std::string_view remaining;
    // At 0x524294 the original bytes have already reached the checksum callback.
    // The Lua reader returns its byte count through the third argument.
    const uint32_t sizeOut = read32(g_esp + 0x10);
    const uint32_t buffer = g_esi, count = read32(sizeOut);
    if (buffer < 4 || count > 512) return;
    if (count) {
        const std::string_view chunk(static_cast<const char*>(ptr(buffer, count)), count);
        const uint32_t file = read32(buffer - 4);
        if (buffer != scriptBuffer || file != scriptFile) remaining = {};
#ifdef FO2_IOS
        if (chunk.find("--// OptionsMenu.bed") != std::string_view::npos) {
            remaining = options;
        } else if (chunk.find("--// MultiplayerLobby.bed") != std::string_view::npos) {
            remaining = lobby;
        } else
#endif
        if (chunk.find("--// MultiplayerMenu.bed") != std::string_view::npos &&
            (!fo2OnlineEnabled() || fo2OpenSpyGameId())) {
            remaining = multiplayer;
        } else {
            return;
        }
        scriptBuffer = buffer;
        scriptFile = file;
        return;
    }
    if (buffer != scriptBuffer || read32(buffer - 4) != scriptFile || remaining.empty()) return;
    const uint32_t added = std::min<size_t>(512, remaining.size());
    std::memcpy(ptr(buffer, added), remaining.data(), added);
    write32(sizeOut, added);
    remaining.remove_prefix(added);
}
static char16_t fo2ChatCyrillicUnit(char16_t unit) {
    if (unit >= 0xc0 && unit <= 0xff) return unit + (u'А' - 0xc0);
    if (unit == 0xa8) return u'Ё';
    if (unit == 0xb8) return u'ё';
    return 0;
}

static bool fo2ChatAsciiLetter(char16_t c) {
    return (c | 0x20) >= 'a' && (c | 0x20) <= 'z';
}

static bool fo2ChatWholeWord(std::u16string_view line, size_t start, size_t end) {
    return (!start || !fo2ChatAsciiLetter(line[start - 1])) &&
           (end == line.size() || !fo2ChatAsciiLetter(line[end]));
}

static bool fo2ChatHasLegacyWord(std::u16string_view line) {
    constexpr std::u16string_view vowels = u"аеёиоуыэюяАЕЁИОУЫЭЮЯ";
    for (size_t start = 0, end = 0; start < line.size(); start = end) {
        bool hasVowel = false, hasConsonant = false, hasLowercase = false;
        end = start;
        while (end < line.size()) {
            const char16_t decoded = fo2ChatCyrillicUnit(line[end]);
            if (!decoded) break;
            const bool vowel = vowels.find(decoded) != vowels.npos;
            hasVowel |= vowel;
            hasConsonant |= !vowel;
            hasLowercase |= decoded >= u'а' || decoded == u'ё';
            ++end;
        }
        if (end == start) { ++end; continue; }
        if (end - start >= 3 && hasVowel && hasConsonant && hasLowercase &&
            fo2ChatWholeWord(line, start, end)) return true;
    }
    return false;
}

static constexpr size_t fo2ChatMaxUnits = 80;
static thread_local bool fo2LegacyChatSender = false;

static void fo2FindChatSenderEncoding() {
    // At the Lua getter's call to TextChat::GetLine, eax is the chat and ecx
    // the zero-based line index. Use the same bounded ring as the getter.
    fo2LegacyChatSender = false;
    constexpr uint32_t capacity = 32, stride = 0xb0;
    const uint32_t count = read32(g_eax);
    if (count > capacity || g_ecx >= count) return;
    const uint32_t base = read32(g_eax + 0x16b4), first = read32(g_eax + 0x16b8);
    if (first < base || first - base >= capacity * stride || (first - base) % stride ||
        !memory->readable(base, capacity * stride)) return;
    const uint32_t firstSlot = (first - base) / stride;
    const auto entry = [&](uint32_t index) { return base + ((index + firstSlot) % capacity) * stride; };
    const uint32_t current = entry(g_ecx);
    const uint32_t senderLow = read32(current), senderHigh = read32(current + 4);
    const auto legacyAt = [](uint32_t address) {
        std::array<char16_t, fo2ChatMaxUnits> raw;
        std::memcpy(raw.data(), ptr(address + 8, sizeof(raw)), sizeof(raw));
        const auto end = std::find(raw.begin(), raw.end(), 0);
        return fo2ChatHasLegacyWord({raw.data(), size_t(end - raw.begin())});
    };
    // The Windows editor can place ANSI bytes in wide slots. A longer word
    // from the same sender disambiguates short messages such as "çà" and "ÿ".
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t address = entry(i);
        if (read32(address) == senderLow && read32(address + 4) == senderHigh && legacyAt(address)) {
            fo2LegacyChatSender = true;
            return;
        }
    }
}

static void fo2LogReceivedChat() {
    // The validated chat packet has just been decoded into a guest wide string.
    const uint32_t length = read32(g_eax + 0x14);
    if (length > fo2ChatMaxUnits) return;
    const uint32_t address = read32(g_eax + 0x18) < 8 ? g_eax + 4 : read32(g_eax + 4);
    std::array<uint16_t, fo2ChatMaxUnits> raw{};
    if (length) std::memcpy(raw.data(), ptr(address, length * sizeof(raw[0])), length * sizeof(raw[0]));
    char units[fo2ChatMaxUnits * 5 + 1]{};
    for (uint32_t i = 0; i < length; ++i) std::snprintf(units + i * 5, 6, " %04X", unsigned(raw[i]));
    std::printf("[FO2 CHAT RX] sender=%08X%08X units=%u utf16:%s\n",
                read32(g_esp + 8), read32(g_esp + 4), length, units);
}

static void fo2RepairChatEncoding() {
    // GetLineText owns the temporary copy. Keep the network text and history raw.
    const uint32_t length = read32(g_eax + 0x14);
    if (!length || length > fo2ChatMaxUnits) return;
    std::array<char16_t, fo2ChatMaxUnits> line;
    const size_t bytes = length * sizeof(line[0]);
    auto* guestLine = ptr(g_esi, bytes);
    std::memcpy(line.data(), guestLine, bytes);
    bool changed = false;
    if (fo2LegacyChatSender) {
        for (size_t start = 0, end = 0; start < length; start = end) {
            end = start;
            while (end < length && fo2ChatCyrillicUnit(line[end])) ++end;
            if (start == end) { ++end; continue; }
            if (!fo2ChatWholeWord({line.data(), length}, start, end)) continue;
            for (size_t i = start; i < end; ++i) line[i] = fo2ChatCyrillicUnit(line[i]);
            changed = true;
        }
    }
    // The stock chat font omits Ё/ё. Its Latin Ë/ë have the same appearance.
    for (size_t i = 0; i < length; ++i) {
        if (line[i] != u'Ё' && line[i] != u'ё') continue;
        line[i] = line[i] == u'Ё' ? u'Ë' : u'ë';
        changed = true;
    }
    if (changed) std::memcpy(guestLine, line.data(), bytes);
}

static void fo2CameraScriptRead(){
    static const bool on=[]{const char* e=std::getenv("FO2_CAM4");return !e||e[0]!='0';}();
    if(!on)return;
    static const char text[]=
        "\nlocal n=0 while Cameras[n+1] do n=n+1 end\n"
        "if n==5 then\n"
        "local a=Cameras[1] local p=a.PositionFrames[1].Offset local t=a.TargetFrames[1].Offset\n"
        "Cameras[6]=Cameras[5] Cameras[5]=Cameras[4]\n"
        "Cameras[4]={AnimationType=a.AnimationType,PositionType=a.PositionType,TargetType=a.TargetType,ZoomType=a.ZoomType,"
        "TrackerType=a.TrackerType,NearClipping=a.NearClipping,FarClipping=a.FarClipping,MinDisplayTime=a.MinDisplayTime,"
        "MaxDisplayTime=a.MaxDisplayTime,LodLevel=a.LodLevel,"
        "PositionFrames={[1]={Offset={p[1],p[2]+0.30,p[3]*0.96}}},"
        "TargetFrames={[1]={Offset={t[1],t[2]+0.35,t[3]}}},ZoomFrames=a.ZoomFrames,TrackerData=a.TrackerData}\n"
        "end\n";
    static uint32_t file=0;static size_t done=0;
    const uint32_t buffer=g_esi;
    if(g_eax>=8){if(std::memcmp(ptr(buffer,8),"Cameras=",8)==0){file=buffer;done=0;}return;}
    if(g_eax||buffer!=file)return;
    const size_t left=sizeof text-1-done,count=std::min<size_t>(left,0x200);
    if(!count){file=0;return;}
    std::memcpy(ptr(buffer,uint32_t(count)),text+done,count);
    done+=count;g_eax=uint32_t(count);
    static bool told=false;if(!told){told=true;std::printf("[FO2] camera 4 added to the cars' camera files\n");}
}
// 0x41A7F0 (eax = a car's engine sound state, [esp+4] = milliseconds since its last update) smooths the engine speed (+0x64),
// the load (+0x68) and a start-up wobble (+0xA0, +0xA4) from one update to the next, and divides by that time. A state value
// that is not finite once stays so for the whole race: every band of the engine sound is then played at volume 0 (user
// report: the player's car silent in about one race in three, its jet flames missing too). FO2_ENGINE_GUARD: 1 (default) a
// time step that is not positive becomes 1 ms and non-finite state is put back to rest; 2 only logs; 0 off.
static void fo2EngineSoundGuard(){
    static const int mode=[]{const char* e=std::getenv("FO2_ENGINE_GUARD");return e?std::atoi(e):1;}();
    if(!mode)return;
    const uint32_t o=g_eax;
    const auto rf=[](uint32_t va){uint32_t raw=read32(va);float v;std::memcpy(&v,&raw,4);return v;};
    const auto wf=[](uint32_t va,float v){uint32_t raw;std::memcpy(&raw,&v,4);write32(va,raw);};
    static int logged=0;
    const float dt=rf(g_esp+4);
    if(!(dt>0.0f)){
        if(logged<12){++logged;NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","[FO2 ENGINE] state %08x: time step %g ms%s",o,double(dt),mode==1?", 1 ms used":"");}
        if(mode==1)wf(g_esp+4,1.0f);
    }
    for(uint32_t at=0x60;at<0xC4;at+=4){
        const float v=rf(o+at);
        if(std::isfinite(v))continue;
        if(logged<12){++logged;NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","[FO2 ENGINE] state %08x +%02x = %g (target speed %g, speed %g, load %g, wobble %g %g, time step %g)%s",
            o,at,double(v),double(rf(o+0x24)),double(rf(o+0x64)),double(rf(o+0x68)),double(rf(o+0xA0)),double(rf(o+0xA4)),double(dt),mode==1?": repaired":"");}
        if(mode!=1)continue;
        if(at==0x64){float t=rf(o+0x24);const float lo=rf(o+0x34),hi=rf(o+0x38);if(!std::isfinite(t))t=lo;if(std::isfinite(lo)&&t<lo)t=lo;if(std::isfinite(hi)&&t>hi)t=hi;wf(o+at,std::isfinite(t)?t:0.0f);}
        else wf(o+at,0.0f);
    }
}
// Opt-in, read-only semantic water observation at the existing physics hook.
// Never changes game memory or promotes collision candidates to render water.
#include "offcamera_car_runtime.inc"
#include "scene_capture.inc"
#ifdef FO2_SIMULATION_ONLY
#include "ipad4_simulation.inc"
#endif
static std::atomic<uint32_t> physicalWaterAsset{0};
extern "C" uint32_t fo2WaterPhysicalAsset(){return physicalWaterAsset.load(std::memory_order_acquire);}
static void fo2WaterSemanticTrace(){
    static const char* signaturesPath=std::getenv("FO2_WATER_PHYSICS_SIGNATURES");
    static bool disabled=false;static uint64_t ticks=0;static unsigned records=0;static uint32_t previousWorld=0,previousSettings=0;static auto previousCall=std::chrono::steady_clock::time_point{};
    if(!signaturesPath||!*signaturesPath||disabled)return;
    try{
        static const auto signatures=fo2water::loadSignatures(signaturesPath);
        auto reader=[](uint32_t address,void* destination,size_t size){
            if(!memory||!memory->readable(address,size))return false;
            std::memcpy(destination,ptr(address,size),size);return true;
        };
        uint32_t physics=0;if(!reader(g_esp+4,&physics,4))return;
        uint32_t settings=0;reader(0x008DA758u,&settings,4);auto now=std::chrono::steady_clock::now();
        bool changed=physics!=previousWorld||settings!=previousSettings||(previousCall.time_since_epoch().count()&&now-previousCall>std::chrono::seconds(2));
        previousCall=now;if(changed){previousWorld=physics;previousSettings=settings;physicalWaterAsset.store(0,std::memory_order_release);}
        if(++ticks%500!=1&&!changed)return;
        auto data=fo2water::observe(physics,signatures,reader,false);
        physicalWaterAsset.store(fo2water::activeCollisionAsset(data),std::memory_order_release);
        if(records>=128)return;++records;
        std::ostringstream matches;matches<<'[';
        for(size_t i=0;i<data.collision.size();++i){if(i)matches<<',';
            matches<<"{\"asset_index\":"<<data.collision[i].asset<<",\"world_offset\":"<<data.collision[i].offset<<",\"object_pointer\":"<<data.collision[i].object<<",\"indirect\":"<<(data.collision[i].indirect?"true":"false")<<'}';}
        matches<<']';
        std::printf("[FO2 WATER SEMANTIC] tick=%llu settings=%08x readable=%d WaterPlane=%u material=%08x shader=%u physics=%08x readable=%d collision-candidates=%s\n",
            (unsigned long long)ticks,data.settings,int(data.settingsReadable),unsigned(data.waterPlane),data.material,data.shader,
            data.physics,int(data.physicsReadable),matches.str().c_str());
        if(const char* session=std::getenv("FO2_METAL_SESSION_DIR")){if(*session){
            auto path=fo2fs::path(session)/"water-semantics.jsonl";std::ofstream file(path,std::ios::app);
            file.exceptions(std::ios::failbit|std::ios::badbit);
            file<<"{\"physics_tick\":"<<ticks<<",\"settings_pointer\":"<<data.settings<<",\"settings_readable\":"<<(data.settingsReadable?"true":"false")
                <<",\"water_plane\":"<<unsigned(data.waterPlane)<<",\"material_pointer\":"<<data.material<<",\"shader_id\":"<<data.shader
                <<",\"physics_pointer\":"<<data.physics<<",\"physics_readable\":"<<(data.physicsReadable?"true":"false")
                <<",\"pointer_probes\":"<<data.pointerProbes<<",\"probe_limit\":"<<(data.probeLimit?"true":"false")<<",\"collision_candidates\":"<<matches.str()<<",\"render_association_verified\":false}\n";
        }}
    }catch(const std::exception& e){disabled=true;physicalWaterAsset.store(0,std::memory_order_release);std::fprintf(stderr,"[FO2 WATER SEMANTIC] Diagnostic disabled: %s\n",e.what());}
}
extern "C" void recomp_hook(uint32_t va){
    if (va == 0x004622DAu && (g_eax == openSpySelectPC || g_eax == openSpySelectZoom)) {
        fo2SelectOpenSpyCatalog(g_eax == openSpySelectZoom);
        g_eax = 34; // Valid palette index. Lua discards the returned color.
        return;
    }
#ifdef FO2_IOS
#ifndef FO2_NO_CAR_PROBE
    if (va == 0x004C9B80u) {
        // RenderViews(context, camera, viewIndex). Capture only the main single-player view.
        static const bool probe = fo2render::carProbeRequested();
        if (probe && memory && g_esp <= UINT32_MAX-16 && memory->readable(g_esp+4,12) && read32(g_esp+12)==0) {
            const uint32_t context=read32(g_esp+4), camera=read32(g_esp+8);
            if(context<=UINT32_MAX-0x1c0 && camera<=UINT32_MAX-0xc0 &&
               memory->readable(context+0x1bc,4) && read32(context+0x1bc)==1 &&
               memory->readable(camera+0x80,64)){
                std::array<float,16> matrix;
                std::memcpy(matrix.data(),ptr(camera+0x80,64),64);
                queueCarProbeCamera(fo2render::carProbeCameraFromGuest(matrix.data()));
            }
        }
        return;
    }
#endif
    if (va == 0x004622DAu) {
        if (g_eax == touchLayoutPaletteRequest) {
            g_eax = 34;
            touchLayoutRequested.store(true, std::memory_order_relaxed);
        } else if (g_eax == lobbyChatOn || g_eax == lobbyChatOff) {
            std::lock_guard lock(lobbyChatMutex);
            lobbyChatAvailable.store(g_eax == lobbyChatOn, std::memory_order_relaxed);
            lobbyChatPending.clear();
            lobbyChatLine.clear();
            g_eax = 34;
        } else if (g_eax == lobbyChatPoll) {
            std::lock_guard lock(lobbyChatMutex);
            lobbyChatLine.clear();
            lobbyChatLine.swap(lobbyChatPending);
            lobbyChatPollColor = int(lobbyChatLine.size() << 16);
            g_eax = 34;
        } else if (g_eax >= lobbyChatFirstUnit && g_eax < lobbyChatFirstUnit + lobbyChatMaxUnits) {
            const auto index = g_eax - lobbyChatFirstUnit;
            const auto unit = index < lobbyChatLine.size() ? lobbyChatLine[index] : 0;
            // The lobby's WString is a Lua byte string with little-endian
            // UTF-16 units. Carry one unit in the red and green channels.
            lobbyChatPollColor = int(((unit & 0xff) << 16) | (unit & 0xff00));
            g_eax = 34;
        }
        return;
    }
    if (va == 0x004622E1u) {
        if (lobbyChatPollColor >= 0) g_edi = std::exchange(lobbyChatPollColor, -1);
        return;
    }
    if (va == 0x004BF19Bu) {
        // EDX contains the local stunt player's phase (player + 0x4F0).
        // The next comparison selects either Launch or Aerobatics/Nudge.
        lastStuntFlightHudNs.store(g_edx == 3 ? stuntHudTimeNs() : 0,
                                  std::memory_order_relaxed);
        return;
    }
    if (va == 0x004B99C8u) {
        // PRESS_TO_END (localization ID 2093) is drawn repeatedly while active.
        // Publish directly: HUD work and Present can run on different threads.
        const int64_t now = stuntHudTimeNs();
        const int64_t previous = lastStuntSkipPromptNs.exchange(now, std::memory_order_relaxed);
        if (!previous || now - previous >= stuntHudFreshnessNs)
            std::printf("[FO2 IOS HUD] stunt end prompt drawn\n");
        return;
    }
#endif
    if(va==0x0056C850u){
        fo2WaterSemanticTrace();
        fo2ScenePlacementTick();
        fo2SceneInputTick();
        lastSteppedRaceManager.store(read32(raceManagerSlot),std::memory_order_release);
        // GameFlow: 0x425575/0x436B14 load the root at 0x8E8410 and
        // compare root+0x4AC with GR_STUNT (2). Sample on the guest thread,
        // where allocation/lifetime changes are serialized by machine.
        uint32_t flow=memory&&memory->readable(0x008E8410u,4)?read32(0x008E8410u):0;
        raceRule.store(flow&&flow<=UINT32_MAX-0x4ACu&&memory->readable(flow+0x4ACu,4)?read32(flow+0x4ACu):0,std::memory_order_relaxed);
        lastRacePhysics.store(std::chrono::steady_clock::now().time_since_epoch().count(),std::memory_order_relaxed);physicsSteps.fetch_add(1,std::memory_order_relaxed);
        // FO2_PHYSICS_HALF=1: the game runs a tick every 10 ms and steps its physics world in each. The world step takes
        // its time step as an argument ([esp+8], 0.01) and its forces are computed inside it: here it runs one tick in
        // two with 0.02, the cars' own logic staying at 100 Hz. Slow CPUs only: the handling can change.
        static const bool half=[]{const char* e=std::getenv("FO2_PHYSICS_HALF");return e&&e[0]=='1';}();
        if(half){
            static uint32_t tick=0;
            if(++tick&1)g_recomp_skip_function=1;
            else{const float dt=0.02f;uint32_t bits;std::memcpy(&bits,&dt,4);write32(g_esp+8,bits);}
        }
    }
    // 0x451386: the game has just set its video system's "on" flag (0x8DA61C, read only by the AVI player
    // 0x4C8F00). The videos (menu backgrounds, attract demos) are decoded by the system's FFmpeg
    // (native/fo2_video.c); without it the flag is cleared and every video takes the player's own "no video" path.
    // FO2_VIDEOS=0 / 1 forces them off / on.
    else if(va==0x00451386u){
        const char* e=std::getenv("FO2_VIDEOS");
        if(!(e?e[0]=='1':fo2_video_available()!=0))write32(0x8DA61Cu,0);
    }
    else if(va==0x00409520u){if(fo2SceneParkAi(g_ecx))g_recomp_skip_function=1;}
    else if(va==0x0041A7F0u)fo2EngineSoundGuard();
    else if(va==0x004FF087u)fo2LogReceivedChat();
    else if(va==0x004FF405u)fo2FindChatSenderEncoding();
    else if(va==0x004FF41Au)fo2RepairChatEncoding();
    else if(va==0x004C8320u)fo2_video_close(g_esi);   // the player (esi) closes its streams
    else if(va==0x00524276u){fo2CameraScriptRead();fo2TestLevelRead();}
    else if(va==0x00524294u)fo2MenuScriptRead();
    else if(va==0x005021D8u||va==0x00502185u)fo2TransferOpenSpyChecksum(va==0x00502185u);
#ifdef FO2_IOS
    else if(va==0x00502A20u)fo2StoreOpenSpyDataChecksum();
    else if(va==0x004E571Fu||va==0x004EEA29u)fo2RestorePeerDataChecksum();
    else if(va==0x00502AF3u){
        std::lock_guard lock(openSpyChecksumMutex);
        if(openSpyChecksum.front())
            std::memcpy(ptr(g_eax,openSpyChecksum.size()),openSpyChecksum.data(),openSpyChecksum.size());
    }
#endif
    // 0x4C8F00 (player*, file name, flags): the Zoom release's logo takes the place of the first boot movie.
    else if(va==0x004C8F00u){
        static const bool skip=[]{const char* e=std::getenv("FO2_SKIP_LOGO");return !e||e[0]!='0';}();
        static const bool intro=[]{const char* e=std::getenv("FO2_SKIP_INTRO");return e&&e[0]=='1';}();
        const uint32_t name=read32(g_esp+8);const std::string movie=name?guestString(name):"";
        if(fo2_video_skip_startup(movie.c_str(),skip,intro)){NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 VIDEO","Skipping startup movie: %s",movie.c_str());g_eax=0;g_recomp_skip_function=1;}
    }
    // 0x5B06A0 rejects any adapter mode narrower than 512 or lower than 384. The mode EnumAdapterModes just wrote to
    // [esp+0x1C] / [esp+0x20] is raised for the two compares and restored right after them (RG351P: 480x320).
    else if(va==0x005B06FAu){
        fo2ModeWidth=read32(g_esp+0x1C);fo2ModeHeight=read32(g_esp+0x20);
        if(fo2ModeWidth<0x200u)write32(g_esp+0x1C,0x200u);
        if(fo2ModeHeight<0x180u)write32(g_esp+0x20,0x180u);
    }
    else if(va==0x005B0716u){write32(g_esp+0x1C,fo2ModeWidth);write32(g_esp+0x20,fo2ModeHeight);}
    // 0x4207AA: `call FSOUND_Init` with (mixrate, 64, 0x2000) on the stack. With no hardware buffers (the
    // runtime's DirectSound has none) FMOD mixes every sound in those 64 software channels, and a crash's
    // debris sounds stole each other's channels: cut off half way. FO2_FMOD_CHANNELS (default 128, 0 = as
    // the game asks).
    else if(va==0x004207AAu){
        static const uint32_t channels=[]{const char* e=std::getenv("FO2_FMOD_CHANNELS");return e?uint32_t(std::atoi(e)):128u;}();
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","FSOUND_Init(%u Hz, %u channels, 0x%x)%s",read32(g_esp),read32(g_esp+4),read32(g_esp+8),
                        channels&&channels<=1024?": channels raised":"");
        if(channels&&channels<=1024)write32(g_esp+4,channels);
    }
    // FO2_FMOD_TRACE=1: the FMOD entries the game's sound layer calls most (config/hooks.txt), with their first
    // four stack arguments, the time and the caller's thread (the debris sounds that stop as soon as they start).
    // Not every entry takes four arguments (0x615B31 is `ret 4`: the channel only): the rest is the caller's
    // stack, read here, never written.
    else if(va>=0x00610000u&&va<0x00630000u){
        if(va==0x0061AB73u)fmodStartGain(read32(g_esp+4),read32(g_esp+8));
        static const bool trace=[]{const char* e=std::getenv("FO2_FMOD_TRACE");return e&&e[0]=='1';}();
        static std::atomic<uint32_t> budget{200000};
        if(trace&&budget.fetch_sub(1,std::memory_order_relaxed)>0){
            static const auto t0=std::chrono::steady_clock::now();
            const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
            std::printf("[FMOD] %10.2f %08x(%08x %08x %08x %08x)%s\n",ms,va,read32(g_esp+4),read32(g_esp+8),read32(g_esp+12),read32(g_esp+16),
                        nfsIsGameThread()?"":" (other thread)");
            // PlaySoundEx (0x616483): the FSOUND_SAMPLE it plays, once per sample (its length and format fields)
            if(va==0x00616483u){
                static std::set<uint32_t> dumped;const uint32_t sample=read32(g_esp+8);
                if(sample&&dumped.insert(sample).second){
                    std::string line;char item[12];
                    for(uint32_t i=0;i<40;++i){std::snprintf(item,sizeof item," %08x",read32(sample+0x100+4*i));line+=item;}   // after the 256-byte name
                    std::printf("[FMOD] sample %08x:%s\n",sample,line.c_str());
                }
            }
        }
    }
}
// The in-race pause menu: in a single race it stops the physics, but in a LAN race the race goes on under it, so the pad
// stayed on its race mapping and the confirm button sent accelerate (the quit confirmation could not be validated).
// Memory snapshots of a single race, pause opened and closed twice (docs/NOTES.md): 0x8DA4EC, 0x8DA4F8, 0x8DA514 and
// the menu layer's 0x8DBE34 are 1 exactly while it is open, 0 otherwise. Either one counts. FO2_PAUSE_FLAG=0: physics only.
bool fo2PauseMenuOpen(){
#ifdef FO2_IOS
    static const bool on=[]{const char* e=std::getenv("FO2_PAUSE_FLAG");return !(e&&e[0]=='0');}();
    if(!on)return false;
#endif
    return guestImageMapped.load(std::memory_order_acquire)&&
           (read32(0x008DBE34u)==1u||read32(0x008DA4ECu)==1u);
}
bool fo2RaceStepping(){
    const int64_t last=lastRacePhysics.load(std::memory_order_relaxed);
    return last&&std::chrono::steady_clock::now().time_since_epoch().count()-last<int64_t(std::chrono::nanoseconds(std::chrono::milliseconds(300)).count());
}
bool fo2InRace(){
    static const bool usePauseFlag=[]{const char* e=std::getenv("FO2_PAUSE_FLAG");return !(e&&e[0]=='0');}();
    return fo2RaceStepping()&&(!usePauseFlag||!fo2PauseMenuOpen());
}
bool fo2RaceSceneVisible(){
    if(fo2RaceStepping())return true;
    const uint32_t race=lastSteppedRaceManager.load(std::memory_order_acquire);
    // Stunt tutorials suspend physics while the track is still on screen.
    return race && read32(raceManagerSlot)==race &&
           (fo2PauseMenuOpen() || raceRule.load(std::memory_order_relaxed)==2);
}
static void testPausedRaceRendering(){
    const auto oldTick=lastRacePhysics.exchange(0);
    const auto manager=read32(raceManagerSlot), menu=read32(0x008DBE34u), pause=read32(0x008DA4ECu);
    // This is an identity token only; the predicate must never dereference it.
    constexpr uint32_t testRace=0x10001000;
    const auto oldRace=lastSteppedRaceManager.exchange(testRace);
    write32(raceManagerSlot,testRace);
    write32(0x008DBE34u,1);write32(0x008DA4ECu,0);
    bool paused=fo2RaceSceneVisible()&&!fo2InRace();
    write32(0x008DBE34u,0);write32(0x008DA4ECu,1);
    bool secondFlag=fo2RaceSceneVisible();
    write32(raceManagerSlot,0);
    bool unloaded=!fo2RaceSceneVisible();
    write32(raceManagerSlot,testRace+16);
    bool replaced=!fo2RaceSceneVisible();
    write32(raceManagerSlot,testRace);write32(0x008DA4ECu,0);
    bool frontend=!fo2RaceSceneVisible();
    const auto oldRule=raceRule.exchange(2);
    bool tutorial=fo2RaceSceneVisible()&&!fo2InRace();
    write32(raceManagerSlot,0);
    bool ended=!fo2RaceSceneVisible();
    write32(raceManagerSlot,testRace);
    raceRule.store(oldRule);
    lastRacePhysics.store(std::chrono::steady_clock::now().time_since_epoch().count());
    bool resumed=fo2RaceSceneVisible()&&fo2InRace();
    write32(raceManagerSlot,manager);write32(0x008DBE34u,menu);write32(0x008DA4ECu,pause);
    lastSteppedRaceManager.store(oldRace);lastRacePhysics.store(oldTick);
    if(!(paused&&secondFlag&&unloaded&&replaced&&frontend&&tutorial&&ended&&resumed))throw GuestStop("Paused race render-state regression");
    std::puts("[FO2 SCENE CHECK] paused race retains render eligibility; frontend, unload, resume and input checks passed");
}
bool fo2StuntEvent(){return fo2InRace()&&raceRule.load(std::memory_order_relaxed)==2;}
#ifdef FO2_IOS
bool fo2StuntSkipPromptVisible() {
    const int64_t last = lastStuntSkipPromptNs.load(std::memory_order_relaxed);
    // Avoid flicker on frames that take longer than the usual 30 FPS budget.
    return last && stuntHudTimeNs() - last < stuntHudFreshnessNs;
}
bool fo2StuntFlightControlsVisible() {
    const int64_t last = lastStuntFlightHudNs.load(std::memory_order_relaxed);
    return last && stuntHudTimeNs() - last < stuntHudFreshnessNs;
}
#endif
void setGuestPad(const float axes[6],uint32_t buttons,int hatX,int hatY){
    std::lock_guard<std::mutex> lock(inputMutex);
    for(unsigned i=0;i<6;++i)inputPad.axis[i]=std::max(-1.f,std::min(1.f,axes[i]));
    inputPad.buttons=buttons;inputPad.hatX=hatX;inputPad.hatY=hatY;
}
void setGuestPadConnected(bool connected){
    std::lock_guard<std::mutex> lock(inputMutex);
    if(connected!=inputPadConnected)NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Gamepad %s",connected?"connected":"disconnected");
    inputPadConnected=connected;if(!connected)inputPad=InputPad{};
}
bool guestGamepadInUse(){return inputPadAcquired.load()>0;}
void setGuestDisplaySize(unsigned width,unsigned height){displayWidth=width;displayHeight=height;}
void setGuestResolution(unsigned width,unsigned height){
    std::lock_guard<MachineMutex> lock(machine);if(memory)return;
    if(width<320||height<240||width>8192||height>8192){renderWidth=renderHeight=0;return;}
    renderWidth=width;renderHeight=height;
#if defined(FO2_RENDER_HOST)
    fo2render::setRenderSize(width,height);
#endif
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Selected render resolution %ux%u",width,height);
}
void setGuestFrameLimit(unsigned framesPerSecond){
    frameLimit=(framesPerSecond>=30&&framesPerSecond<=240)?framesPerSecond:0;
    // The game paces itself to 1/60 s; let it run at the cap (uncapped: the 120 Hz display).
    nfs_widescreen_set_frame_rate(frameLimit.load()?frameLimit.load():120);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Android frame limit %u FPS (0 means uncapped)",frameLimit.load());
}
void setGuestKey(unsigned scan,bool down){if(scan>=256)return;std::lock_guard<std::mutex> lock(inputMutex);if(bool(inputKeys[scan])==down)return;inputKeys[scan]=down?0x80:0;recordInputKey(scan,down);enqueueGuestKey(scan,down);}
void clearGuestInput(){std::lock_guard<std::mutex> lock(inputMutex);for(unsigned scan=0;scan<256;++scan)if(inputKeys[scan]){recordInputKey(scan,false);enqueueGuestKey(scan,false);}inputKeys.fill(0);inputMouseButtons.fill(0);inputMouseX=inputMouseY=inputMouseZ=0;}
void setGuestPointer(float x,float y,int phase){
    guestPointerX=std::clamp(x,0.f,1.f);guestPointerY=std::clamp(y,0.f,1.f);
    if(phase!=1){std::lock_guard<std::mutex> lock(inputMutex);inputMouseButtons[0]=phase==0?0x80:0;}
    enqueueGuestPointer(phase);
}
void getGuestPointer(float& x,float& y){x=guestPointerX.load();y=guestPointerY.load();}
// The cursor the game selected (SetCursor), for the D3D9 layer to draw at the pointer; null while hidden
// (ShowCursor count below 0) or before the game loaded one.
extern "C" const uint32_t* guestCursorImage(int* width,int* height,int* hotX,int* hotY,float* x,float* y){
    if(cursorVisibility<0||!currentCursor)return nullptr;
    std::shared_ptr<const win32x::CursorImage> image;
    {std::lock_guard<std::mutex> lock(win32x::cursorMutex);auto it=win32x::cursorImages.find(currentCursor);image=it!=win32x::cursorImages.end()?it->second:win32x::firstCursor;}
    if(!image)return nullptr;   // images live until exit (DestroyCursor keeps them)
    *width=image->width;*height=image->height;*hotX=image->hotX;*hotY=image->hotY;*x=guestPointerX.load();*y=guestPointerY.load();
    return image->rgba.data();
}
bool guestCursorIsCrosshair(){
    if(cursorVisibility<0||!currentCursor)return false;
    std::lock_guard<std::mutex> lock(win32x::cursorMutex);auto it=win32x::cursorImages.find(currentCursor);
    return it!=win32x::cursorImages.end()&&it->second->crosshair;
}
extern "C" int as2CursorIsCrosshair(){return guestCursorIsCrosshair()?1:0;}   // for the D3D9 layer's overlay
void turnGuestWheel(int notches){enqueueGuestWheel(notches);}
void setGuestRightButton(bool down){
    {std::lock_guard<std::mutex> lock(inputMutex);inputMouseButtons[1]=down?0x80:0;}
    enqueueGuestRightButton(down);
}
void typeGuestText(const std::vector<uint32_t>& characters){enqueueGuestText(characters);}
void setGuestOnlineServer(const std::string& host){std::lock_guard<MachineMutex> lock(machine);if(!memory&&!host.empty())onlineServer=host;}
void setGuestWidescreen(bool enabled){std::lock_guard<MachineMutex> lock(machine);if(!memory)guestWidescreen=enabled;}
void setGuestUserLanguageID(uint16_t languageID) {
    std::lock_guard<MachineMutex> lock(machine);
    if (!memory) guestUserLanguageID = languageID;
}
void setGuestLanguage(const char* language){
    std::lock_guard<MachineMutex> lock(machine);if(memory)return;
    if(language){
        if(std::strcmp(language,"English")==0||std::strcmp(language,"english")==0||std::strcmp(language,"en")==0||std::strcmp(language,"English UK")==0||std::strcmp(language,"English US")==0){
            guestLanguage="English UK";
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Selected guest language: %s",guestLanguage.c_str());
            return;
        }
    }
    for(const char* known:{"Spanish","English UK","French","German","Italian","Russian","Czech","Polish","Hungarian","Dutch","Swedish","Danish","Japanese","Korean","Chinese (Traditional)","Thai"})
        if(language&&std::strcmp(known,language)==0){guestLanguage=known;NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Selected guest language: %s",known);return;}
    guestLanguage="Spanish";
}

// D3D9 bridge (R36S render thread): wait for the render thread with the guest machine released.
void waitWithoutGuestMachine(const std::function<void()>& wait){
    if(!machineLease||!machineLease->owns_lock()||!machine.heldByMe()){wait();return;}
    State saved;saved.save();machineLease->unlock();
    try{wait();}catch(...){machineLease->lock();saved.load();throw;}
    machineLease->lock();saved.load();
}
extern "C" bool nfsParallelGuest(){return parallelGuest;}
// Crash report (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT): what faulted, the guest registers as last synchronised by this
// thread, and the host call chain by frame pointers (the lifted functions are host functions, so this is the guest's call
// chain: resolve the addresses with the binary's symbol table). Written to stderr, which the launcher sends to log.txt.
#include <signal.h>
#ifdef __APPLE__
#include <sys/ucontext.h>
#include <mach-o/dyld.h>
#else
#include <ucontext.h>
#endif
#ifdef __APPLE__
static const uintptr_t crashImageBase=reinterpret_cast<uintptr_t>(_dyld_get_image_header(0));
// Emit the minimum report before TLS, stdio locks, or frame-pointer walking.
// The diagnostic must survive a second fault in the detailed reporter below.
static void macCrashRecord(int sig, siginfo_t* info, const ucontext_t* uc){
    char output[256]; size_t length=0;
    auto text=[&](const char* value){while(*value)output[length++]=*value++;};
    auto hex=[&](uint64_t value){
        const char* digits="0123456789abcdef";text("0x");
        for(int shift=60;shift>=0;shift-=4)output[length++]=digits[(value>>shift)&15];
    };
    text("[FO2 FAULT] signal=");hex(sig);
    text(" code=");hex(info->si_code);
    text(" pc=");hex(uc->uc_mcontext->__ss.__pc);
    text(" lr=");hex(uc->uc_mcontext->__ss.__lr);
    text(" sp=");hex(uc->uc_mcontext->__ss.__sp);
    text(" image=");hex(crashImageBase);
    text(" address=");hex(reinterpret_cast<uintptr_t>(info->si_addr));
    text("\n");
    (void)!write(STDERR_FILENO,output,length);
}
#endif
static void nfsCrashHandler(int sig,siginfo_t* info,void* context){
#ifdef FO2_STREAM_COST
    if ((sig==SIGBUS || sig==SIGSEGV) && info &&
        fo2streamcost::fault(reinterpret_cast<uintptr_t>(info->si_addr))) return;
#endif
#ifdef __APPLE__
    macCrashRecord(sig,info,static_cast<const ucontext_t*>(context));
#endif
    static std::atomic<int> entered{0};
    if(entered.fetch_add(1))_exit(128+sig);
    const ucontext_t* uc=static_cast<const ucontext_t*>(context);
    #ifdef __APPLE__
    const uint64_t pc=uc->uc_mcontext->__ss.__pc,lr=uc->uc_mcontext->__ss.__lr;
#if defined(__arm__)
    // ARMv7 has no ARM64 frame record. Keep the fault PC and link register.
    uintptr_t fp=0;
#else
    uintptr_t fp=uc->uc_mcontext->__ss.__fp;
#endif
#else
    const uint64_t pc=uc->uc_mcontext.pc,lr=uc->uc_mcontext.regs[30];uint64_t fp=uc->uc_mcontext.regs[29];
#endif
    const uint64_t address=reinterpret_cast<uint64_t>(info->si_addr);
    char name[32]="?";pthread_getname_np(pthread_self(),name,sizeof name);
    std::fprintf(stderr,"[FO2 CRASH] signal %d, address %llx",sig,static_cast<unsigned long long>(address));
    const auto base=static_cast<uintptr_t>(g_mem_base);
    if(base && address>=base && address-base<GuestMemory::size)std::fprintf(stderr," (guest %08llx)",static_cast<unsigned long long>(address-base));
    std::fprintf(stderr,", pc %llx lr %llx, thread %s (guest thread %u)\n",static_cast<unsigned long long>(pc),static_cast<unsigned long long>(lr),name,guestThreadId);
    std::fprintf(stderr,"[FO2 CRASH] guest eax %08x ecx %08x edx %08x ebx %08x esp %08x ebp %08x esi %08x edi %08x\n",g_eax,g_ecx,g_edx,g_ebx,g_esp,g_ebp,g_esi,g_edi);
    std::fprintf(stderr,"[FO2 CRASH] chain: %llx %llx",static_cast<unsigned long long>(pc),static_cast<unsigned long long>(lr));
    for(int i=0;i<40&&fp>0x10000&&!(fp&7);++i){
        const uint64_t* frame=reinterpret_cast<const uint64_t*>(fp);
        const uint64_t next=frame[0],ret=frame[1];
        std::fprintf(stderr," %llx",static_cast<unsigned long long>(ret));
        if(next<=fp)break;
        fp=next;
    }
    std::fprintf(stderr,"\n");std::fflush(stderr);
    signal(sig,SIG_DFL);raise(sig);
}
extern "C" void nfsInstallCrashHandler(){
#ifdef FO2_ADDRESS_SANITIZER
    // Preserve the sanitizer's handlers and alternate signal stack, on every
    // native thread. Its report identifies the original invalid host access.
    return;
#endif
    #ifdef __APPLE__
    alignas(16) static thread_local unsigned char alternateStack[64u<<10];
    stack_t stack{};stack.ss_sp=alternateStack;stack.ss_size=sizeof alternateStack;
    if(sigaltstack(&stack,nullptr))perror("FO2 sigaltstack");
#endif
    struct sigaction action{};action.sa_sigaction=nfsCrashHandler;action.sa_flags=SA_SIGINFO|SA_ONSTACK;sigemptyset(&action.sa_mask);
    for(int sig:{SIGSEGV,SIGBUS,SIGILL,SIGFPE,SIGABRT})sigaction(sig,&action,nullptr);
}

#if defined(FO2_RENDER_HOST)
extern "C" void fo2_reset_decision(uint32_t player,const char* stage) {
    static const bool enabled=[] {
        const auto* capture=std::getenv("FO2_SCENE_RESET_CAPTURE");
        return capture && !std::strcmp(capture,"1");
    }();
    if (!enabled || read32(player+0x36c)!=1) return;
    std::fprintf(stderr,"[FO2 RESET DECISION] frame=%u stage=%s player=%u mode=%u active=%u\n",
                 fo2render::presentedFrames(),stage,read32(player+0x368),read32(player+0x4a4),read32(player+0x4a8));
}

#ifdef FO2_D3DX_LIFTED
// Cacheable D3D9 COM entry: the method comes from the call's VA (nfs_icall_va), not from a lookup side
// effect, so call sites can cache it (arm64_guest.h NFS_ICALL_RESOLVE).
// Both cached and uncached guest calls share one queue attempt.
static void d3dDispatchFromCallVa(){
    const uint32_t token=nfs_icall_va;
    // NFSU2_D3D_GENERIC_STATS=1: which methods still take this generic path (logged every 600 frames)
    static const bool genericStats=std::getenv("NFSU2_D3D_GENERIC_STATS")!=nullptr;
    if(__builtin_expect(genericStats,0)){
        static std::unordered_map<uint32_t,uint64_t> counts;static uint32_t lastReport=0;++counts[token];
        const uint32_t frame=fo2render::presentedFrames();
        if(frame>=lastReport+600){lastReport=frame;std::vector<std::pair<uint64_t,uint32_t>> rows;for(auto& c:counts)rows.push_back({c.second,c.first});
            std::sort(rows.rbegin(),rows.rend());std::string line;
            for(size_t i=0;i<rows.size()&&i<12;++i)line+=" k"+std::to_string((rows[i].second-0x7e000000u)/4096)+"/m"+std::to_string(((rows[i].second-0x7e000000u)%4096)/16)+"="+std::to_string(rows[i].first/600);
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","[D3D9 generic] calls per frame:%s",line.c_str());counts.clear();}
    }
    d3dToken=token;d3dDispatch();}
#endif
#if defined(NFS_R36S)
static bool directStateEnabled() {
    static const bool enabled=[] {
        const auto* flag=std::getenv("FO2_DIRECT_STATE");
        return !flag || std::strcmp(flag,"0");
    }();
    return enabled && parallelGuest && fo2scene::live() && !offcameraFrame.busy;
}
static bool graphicsShortcutsEnabled() {
#ifdef FO2_D3DX_LIFTED
    static const bool enabled=[] {
        const char* setting = std::getenv("NFSU2_D3D_SHORTCUTS");
        return !setting || *setting != '0';
    }();
    return enabled;
#else
    return true;
#endif
}
extern "C" int nfsD3dDeviceCallShortcut(uint32_t method,const uint32_t* args,uint32_t* count);
extern "C" void fo2_set_raster(Fo2RasterProperty property,uint32_t value) {
    fo2render::submitRaster(property,value);
    qpcStreak=0;
}

extern "C" void fo2_reset_texture_stages(void) {
    fo2render::resetTextureStages();
    qpcStreak=0;
}

extern "C" void fo2_set_sampler(uint32_t slot,Fo2SamplerProperty property,uint32_t value) {
    fo2render::submitSampler(slot,property,value);
    qpcStreak=0;
}

extern "C" void fo2_validate_driver_bones(uint32_t bones) {
    // The guest transposes into shared scratch before submitting VS37+.
    if (bones>fo2guest::DriverPalette::maxBones) throw GuestStop("Driver palette exceeds vertex rows");
}

extern "C" void fo2_set_float_constants(Fo2ConstantStage stage,uint32_t first,uint32_t rows,const void* data) {
    fo2render::submitFloatConstants(stage,first,rows,data);
    qpcStreak=0;
}

extern "C" void fo2_set_transform(Fo2TransformSlot slot,const void* matrix) {
    fo2render::submitTransform(slot,fo2render::readPayload<fo2render::TransformMatrix>(matrix));
    qpcStreak=0;
}

extern "C" void fo2_set_viewport(uint32_t x,uint32_t y,uint32_t width,uint32_t height) {
    fo2render::submitViewport({x,y,width,height,0.f,1.f});
    qpcStreak=0;
}

extern "C" void fo2_reset_surface_material(void) {
    fo2render::SurfaceMaterial material{};
    material.diffuse=material.ambient={1.f,1.f,1.f,1.f};
    fo2render::submitSurfaceMaterial(material);
    qpcStreak=0;
}

extern "C" void fo2_frame_clear(uint32_t flags,uint32_t color,uint32_t depthBits) {
    fo2render::ClearRegion region{0,flags,color,0,0};
    std::memcpy(&region.depth,&depthBits,sizeof region.depth);
    fo2render::submitFrameClear(region);
    qpcStreak=0;
}

extern "C" int fo2_frame_reset(uint32_t settings) {
    qpcStreak=0;
    return fo2render::submitFrameReset(settings);
}

extern "C" Fo2FrameResult fo2_frame_present() {
#ifdef FO2_SIMULATION_ONLY
    ++simPresent;
#endif
    const auto start=std::chrono::steady_clock::now();
    guestFrameLog();
    qpcStreak=0;
    const auto result=fo2render::submitFramePresent();
    if (result!=FO2_FRAME_QUEUED) guestFramePresented();
    const auto elapsed=std::chrono::steady_clock::now()-start;
    ++bridgeCalls;
    bridgeTime+=elapsed;
    presentTime+=elapsed;
    finishGuestPresent(result);
    return result;
}

#include "display.inc"

#ifdef FO2_D3DX_LIFTED
bool fo2MatchesDescriptor(uint32_t handle,uint32_t descriptor);
// An indirect call reduces the descriptor to kind and method. A stale
// descriptor must fail before that conversion can target a replacement.
// Shared non-graphics call sites still use their original vtables.
static uint32_t checkedGraphicsFallback(uint32_t table,uint32_t stack,const uint32_t* values=nullptr) {
    if (fo2_descriptor_kind(table) && !fo2MatchesDescriptor(values ? values[0] : read32(stack),table))
        throw std::runtime_error("Stale graphics descriptor");
    return 0;
}

uint32_t fo2SetupWords(uint32_t handle,uint32_t table,uint32_t method);
uint32_t fo2SubmitSetup(uint32_t method,const uint32_t* args);
extern "C" uint64_t fo2_setup_call(uint32_t table,uint32_t method,uint32_t stack) {
    if (!directStateEnabled() || !graphicsShortcutsEnabled()) return checkedGraphicsFallback(table,stack);
    uint32_t args[7]{};
    std::memcpy(args,ptr(stack,4),4);
    const auto words=fo2SetupWords(args[0],table,method);
    if (!words || words>7) return checkedGraphicsFallback(table,stack);
    if (words>1) std::memcpy(args+1,ptr(stack+4,4*(words-1)),4*(words-1));
    const auto status=fo2SubmitSetup(method,args);
    qpcStreak=0;
    return (uint64_t(words*4)<<32) | status;
}

uint32_t fo2SurfaceWords(uint32_t handle,uint32_t table,uint32_t method);
uint64_t fo2SubmitSurface(uint32_t method,const uint32_t* args);
#endif
#if defined(__APPLE__)
extern "C" uint32_t fo2_save_frame(uint32_t filename,uint32_t crop) {
    qpcStreak=0;
    return saveGameBitmap(filename,crop);
}
extern "C" uint32_t fo2_upload_mip(uint32_t stack,const uint32_t* local) {
    std::vector<uint32_t> args(10);
    std::memcpy(args.data(),ptr(stack,40),40);
    qpcStreak=0;
    return convertGameSurface(args,local && local[0] ? UploadMip{local[0],local[1],local[2]} : UploadMip{});
}
#endif

#ifdef FO2_D3DX_LIFTED
extern "C" uint64_t fo2_surface_call(uint32_t table,uint32_t method,uint32_t stack) {
    if (!directStateEnabled() || !graphicsShortcutsEnabled()) return checkedGraphicsFallback(table,stack);
    uint32_t args[12]{};
    std::memcpy(args,ptr(stack,4),4);
    // GetSurfaceLevel and GetCubeMapSurface share a slot but differ in arity.
    const auto words=fo2SurfaceWords(args[0],table,method);
    if (!words || words>12) return checkedGraphicsFallback(table,stack);
    if (words>1) std::memcpy(args+1,ptr(stack+4,4*(words-1)),4*(words-1));
    const auto result=fo2SubmitSurface(method,args);
    if (!result) return checkedGraphicsFallback(table,stack);
    qpcStreak=0;
    return result;
}

uint64_t fo2SubmitResource(uint32_t table,uint32_t method,const uint32_t* args,bool direct);
extern "C" uint64_t fo2_resource_call(uint32_t table,uint32_t method,uint32_t stack,
                                      const uint32_t* values,uint32_t words) {
    const auto expected=fo2guest::resourceWords(method);
    if (!expected || !directStateEnabled() || !graphicsShortcutsEnabled()) return checkedGraphicsFallback(table,stack,values);
    if (values ? (words!=expected || (method!=11 && method!=12)) : !table) return checkedGraphicsFallback(table,stack,values);
    // Keep the padding expected by synchronous dispatch, even for Unlock.
    uint32_t args[12]{};
    const auto bytes=expected*sizeof(uint32_t);
    std::memcpy(args,values ? values : ptr(stack,bytes),bytes);
    const auto result=fo2SubmitResource(table,method,args,values!=nullptr);
    if (!result) return checkedGraphicsFallback(table,stack,values);
    qpcStreak=0;
    return result;
}

uint64_t fo2ResourceRef(uint32_t,bool);
extern "C" uint64_t fo2_resource_ref(uint32_t handle,uint32_t release) {
    if (!directStateEnabled() || !graphicsShortcutsEnabled()) return 0;
    const auto result=fo2ResourceRef(handle,release!=0);
    if (result) qpcStreak=0;
    return result;
}
uint32_t fo2CachedDeviceDescriptor(uint32_t handle);
extern "C" uint32_t fo2_cached_device_table(uint32_t handle) {
    return directStateEnabled() ? fo2CachedDeviceDescriptor(handle) : 0;
}
uint32_t fo2DeviceDescriptor();
uint32_t fo2SubmitDevice(uint32_t method,const uint32_t* values,int direct);
extern "C" uint32_t fo2_submit_device(uint32_t table,uint32_t method,uint32_t words,
                                      uint32_t stack,const uint32_t* values,int direct) {
    if (!directStateEnabled()) return checkedGraphicsFallback(table,stack,values);
    // A split setup can be an unrelated interface. Check its table before
    // touching the stack. fo2QueueState also verifies the live device handle.
    const auto current=fo2DeviceDescriptor();
    if (!current || (!direct && table!=current) ||
        !words || words!=fo2guest::stateMethod(method).words) return checkedGraphicsFallback(table,stack,values);
    uint32_t args[5]{};
    if (!values) {
        if (direct || words>5) return checkedGraphicsFallback(table,stack,values);
        std::memcpy(args,ptr(stack,words*4),words*4);
        values=args;
    }
    const auto result=fo2SubmitDevice(method,values,direct);
    if (!result) return checkedGraphicsFallback(table,stack,values);
    qpcStreak=0;
    return result;
}

#endif

static int effectEvalMode() {
    static const int mode=[] {
        const auto* flag=std::getenv("FO2_EFFECT_EVAL");
        if (flag && !std::strcmp(flag,"verify")) return 2;
        return flag && !std::strcmp(flag,"0") ? 0 : 1;
    }();
    return mode;
}

#if defined(FO2_PACKED_ASSETS)
static bool verifyMaterialBindings() {
    static const bool verify=std::getenv("FO2_VERIFY_MATERIALS")!=nullptr || fo2content::verify();
    return verify;
}
#endif

using fo2guest::RegisterCheck;
static RegisterCheck registerCheck(bool group) {
    if (effectEvalMode()!=2) return RegisterCheck::None;
    return group ? RegisterCheck::Group : RegisterCheck::Lifted;
}
uint32_t fo2SubmitMaterialRegisters(const fo2guest::MaterialRegisters&,RegisterCheck);
static uint32_t submitMaterialRegisters(uint32_t key,bool group) {
    const int mode=effectEvalMode();
    if (!mode || !directStateEnabled() || !graphicsShortcutsEnabled()) return 0;
    fo2guest::MaterialRegisters bank;
    // The material globals share one contiguous guest region. Check it
    // once instead of looking up page protection for each vector.
    constexpr uint32_t first=0x8e56f0,end=0x8e5e00;
    if (!memory->writable(first,end-first)) return 0;
    auto read=[](uint32_t a,void* out,size_t n) {
        if (a<first || a>=end || n>end-a) return readSceneGuest(a,out,n);
        std::memcpy(out,ptr(a,n),n);
        return true;
    };
    if (!bank.prepare(key,read32(0x8e5dfc),read32(0x8e5df8)!=0,read,mode==2)) return 0;
    const auto check=registerCheck(group);
    if (check==RegisterCheck::Group && !fo2guest::checkGroupLighting(bank,key,readSceneGuest))
        throw GuestStop("Group lighting register mismatch");
    const auto status=fo2SubmitMaterialRegisters(bank,check);
    if (status>1) qpcStreak=0;
    return status;
}

extern "C" uint32_t fo2_material_registers(uint32_t key) { return submitMaterialRegisters(key,false); }

uint32_t fo2SubmitRegisters(const fo2guest::EffectRegisters&,RegisterCheck);
static uint32_t submitGroupRows(const fo2guest::EffectRegisters& bank) {
    const auto check=registerCheck(true);
    if (check==RegisterCheck::Group && !fo2guest::checkGroupRows(bank,readSceneGuest))
        throw GuestStop("Group vertex register mismatch");
    return fo2SubmitRegisters(bank,check);
}
static uint32_t submitGameRegisters(uint32_t stack,bool stunt,bool group=false) {
    const int mode=effectEvalMode();
    if (!mode || !directStateEnabled() || !graphicsShortcutsEnabled()) return 0;
    fo2guest::EffectRegisters bank;
    if (stunt) {
        if (!bank.prepareStunt(stack,readSceneGuest)) return 0;
    } else if (!bank.prepare(stack,readSceneGuest) || !memory->readable(bank.address,bank.count*16)) return 0;
    const auto status=group ? submitGroupRows(bank) : fo2SubmitRegisters(bank,registerCheck(false));
    if (status>1) qpcStreak=0;
    return status;
}

extern "C" uint32_t fo2_stunt_registers(uint32_t stack) { return submitGameRegisters(stack,true); }
extern "C" uint32_t fo2_effect_registers(uint32_t stack) { return submitGameRegisters(stack,false); }

#ifdef FO2_D3DX_LIFTED
extern "C" unsigned fo2_submit_state(uint32_t descriptor,uint32_t method,uint32_t words,
                                      uint32_t stack,const uint32_t* values) {
    // Slot numbers overlap with unrelated game interfaces.
    const auto kind=fo2_descriptor_kind(descriptor);
    const bool block=kind==11 && (method==4 || method==5);
    const bool recording=kind==2 && method>=59 && method<=61;
    if (!block && kind!=2) return checkedGraphicsFallback(descriptor,stack,values);
    const auto expected=block ? 1u : recording ? (method==59 ? 3u : method==60 ? 1u : 2u)
                                               : fo2guest::stateMethod(method).words;
    if (!words || words!=expected || words>5 || !directStateEnabled())
        return checkedGraphicsFallback(descriptor,stack,values);
    uint32_t args[5]{};
    if (!values) {
        std::memcpy(args,ptr(stack,words*4),words*4);
        values=args;
    }
    if (!fo2MatchesDescriptor(values[0],descriptor)) throw std::runtime_error("Stale graphics descriptor");
    if (!((block || recording) ? fo2QueueBlock(method,values) : fo2QueueState(method,values))) return 0;
    qpcStreak=0;
    return words*4;
}
#endif
#ifdef FO2_D3DX_LIFTED
fo2guest::GroupContext fo2ReceiverContext(uint32_t);
uint32_t fo2GroupDescriptor(fo2guest::GroupContext);
#endif
bool fo2QueueBufferBinding(fo2guest::GroupContext context,bool indices,uint32_t buffer,uint32_t stride);
static bool bindGroupBuffer(fo2guest::GroupContext context,uint32_t indices,uint32_t buffer,uint32_t stride) {
    if (!parallelGuest || !fo2scene::live() || offcameraFrame.busy) return false;
    if (!fo2QueueBufferBinding(context,indices,buffer,stride)) return false;
    qpcStreak=0;
    return true;
}
#ifdef FO2_D3DX_LIFTED
extern "C" uint32_t fo2_bind_buffer(uint32_t device,uint32_t indices,uint32_t buffer,uint32_t stride) {
    const auto context=fo2ReceiverContext(device);
    return bindGroupBuffer(context,indices,buffer,stride) ? fo2GroupDescriptor(context) : 0;
}
#endif
bool fo2QueueMaterialBatch(fo2guest::GroupContext context,const fo2scene::MaterialBatch& batch,const fo2guest::DriverPalette*);
static bool submitMaterialRange(fo2guest::GroupContext context,uint32_t indexed,uint32_t topology,
                                    uint32_t start,uint32_t triangles,uint32_t base,uint32_t minimum,
                                    uint32_t vertices,const fo2guest::DriverPalette* palette) {
    if (!parallelGuest || !fo2scene::live() || offcameraFrame.busy) return false;
    fo2scene::MaterialBatch batch{};
    if (!fo2scene::materialBatch(indexed,topology,start,triangles,int32_t(base),minimum,vertices,batch)) return false;
    batch.program=sceneGroupProgram;
#if defined(FO2_PACKED_ASSETS)
    if (batch.program==fo2scene::GroupProgram::Unknown && !gameMaterials.empty()) {
        uint32_t wrapper=0,object=0;
        if (readSceneGuest(0x8e5698,&wrapper,4) && wrapper && wrapper<=UINT32_MAX-0x57 &&
            readSceneGuest(wrapper+0x54,&object,4)) {
            auto it=gameMaterials.find(object);
            if (it!=gameMaterials.end() && it->second.program!=fo2scene::GroupProgram::Unknown) {
                batch.program=it->second.program;
                // Post wrappers live outside the scene slot table. Check the
                // actual bind/restore interval against the active wrapper.
                if (fo2scene::postStride(batch.program)) {
                    if (!it->second.active || object!=boundPostMaterial)
                        throw GuestStop("Inactive post material "+hex(object));
                } else if (verifyMaterialBindings() && batch.program!=fo2guest::activeProgram(readSceneGuest))
                    throw GuestStop("Native material program mismatch");
                static thread_local uint64_t hits=0;
                if ((++hits==1 || hits%10000==0) && std::getenv("FO2_CONTENT_TRACE"))
                    std::fprintf(stderr,"[FO2 CONTENT] material draws=%llu\n",(unsigned long long)hits);
            }
        }
    }
#endif
    if (batch.program==fo2scene::GroupProgram::Unknown)
        batch.program=fo2guest::activeProgram(readSceneGuest);
    const auto accepted=fo2QueueMaterialBatch(context,batch,palette);
    if (auto* audit=fo2guest::sceneAudit(); audit && audit->active) {
        ++audit->ranges[{audit->slot,uint32_t(batch.program),accepted}];
        if (audit->slot==4 && accepted && audit->traceProjectors) {
            if (batch.program==fo2scene::GroupProgram::ShadowProjection) ++audit->projectionDraws[0];
            if (batch.program==fo2scene::GroupProgram::Modulate) ++audit->projectionDraws[1];
        }
        if (audit->slot==22 && batch.program==fo2scene::GroupProgram::Flare && accepted) ++audit->flareQueued;
        if (audit->slot==23 && batch.program==fo2scene::GroupProgram::Masked && accepted) ++audit->mapQueued;
#if defined(__APPLE__)
        if (audit->slot==21) {
            // Lifted calls push a shared return sentinel. Recover the host
            // call chain and remove ASLR before symbolizing with nm.
            void* stack[7]{};
            const int count=backtrace(stack,7);
            fo2guest::SceneLoopAudit::Chain chain{};
            for (int i=1;i<count;++i)
                chain[i-1]=uintptr_t(stack[i])-_dyld_get_image_vmaddr_slide(0)-1;
            ++audit->callers[{uint32_t(batch.program),fo2AuditColorTarget(),chain}];
        }
#endif
    }
    if (accepted) qpcStreak=0;
    return accepted;
}
uint32_t fo2BoundDraw(bool indexed,uint32_t topology,uint32_t start,uint32_t primitives,int32_t base);
extern "C" uint32_t fo2_submit_range(uint32_t indexed,uint32_t topology,uint32_t start,uint32_t primitives,
                                     uint32_t base,uint32_t minimum,uint32_t vertices) {
    qpcStreak=0;
    if (submitMaterialRange(fo2GroupContext(),indexed,topology,start,primitives,base,minimum,vertices,nullptr)) return 0;
    return fo2BoundDraw(indexed,topology,start,primitives,int32_t(base));
}
#ifdef FO2_D3DX_LIFTED
extern "C" uint32_t fo2_draw_range(uint32_t device,uint32_t indexed,uint32_t topology,
                                  uint32_t start,uint32_t triangles,uint32_t base,uint32_t minimum,uint32_t vertices) {
    const auto context=fo2ReceiverContext(device);
    return submitMaterialRange(context,indexed,topology,start,triangles,base,minimum,vertices,nullptr)
        ? fo2GroupDescriptor(context) : 0;
}
#endif
#if defined(FO2_PACKED_ASSETS)
#include "group_submission.inc"
#endif
#ifdef FO2_D3DX_LIFTED
template<uint32_t Method>void d3dDeviceCallShortcut(){
    uint32_t count=0;const auto args=static_cast<const uint32_t*>(ptr(g_esp+4,36));
    if(nfsD3dDeviceCallShortcut(Method,args,&count)){
        qpcStreak=0;g_eax=0;g_esp+=4+count*4;return;}
    d3dDispatchFromCallVa();
}
template<std::size_t... Method>constexpr std::array<recomp_func_t,sizeof...(Method)> deviceShortcutTable(std::index_sequence<Method...>){
    return {{&d3dDeviceCallShortcut<uint32_t(Method)>...}};
}
// AddRef (1) / Release (2) of textures, cube textures, vertex and index buffers (kinds 3, 4, 6, 7).
extern "C" int nfsD3dReferenceShortcut(uint32_t kind,uint32_t method,const uint32_t* args,uint32_t* result);
template<uint32_t Kind,uint32_t Method>void d3dReferenceShortcut(){
    uint32_t result=0;const auto args=static_cast<const uint32_t*>(ptr(g_esp+4,36));
    if(nfsD3dReferenceShortcut(Kind,Method,args,&result)){
        qpcStreak=0;g_eax=result;g_esp+=8;return;}
    d3dDispatchFromCallVa();
}
recomp_func_t referenceShortcut(uint32_t kind,uint32_t method){
    switch(kind*4+method){
    case 3*4+1:return d3dReferenceShortcut<3,1>;case 3*4+2:return d3dReferenceShortcut<3,2>;
    case 4*4+1:return d3dReferenceShortcut<4,1>;case 4*4+2:return d3dReferenceShortcut<4,2>;
    case 6*4+1:return d3dReferenceShortcut<6,1>;case 6*4+2:return d3dReferenceShortcut<6,2>;
    case 7*4+1:return d3dReferenceShortcut<7,1>;case 7*4+2:return d3dReferenceShortcut<7,2>;
    default:return nullptr;
    }
}
constexpr uint32_t deviceMethodCount=119;
const std::array<recomp_func_t,deviceMethodCount> deviceCallShortcuts=deviceShortcutTable(std::make_index_sequence<deviceMethodCount>());
#endif
#endif
#ifdef FO2_D3DX_LIFTED
extern "C" recomp_func_t recomp_lookup_cacheable(uint32_t va){
    if(va>=0x7e001000u&&va<0x7e010000u&&!(va%16)){
        checkGuestProgress();
#if defined(NFS_R36S)
        const uint32_t kind=(va-0x7e000000u)/4096,method=((va-0x7e000000u)%4096)/16;
        if(kind==2&&method<deviceMethodCount&&graphicsShortcutsEnabled())return deviceCallShortcuts[method];
        if((method==1||method==2)&&graphicsShortcutsEnabled())if(recomp_func_t shortcut=referenceShortcut(kind,method))return shortcut;
#endif
        return d3dDispatchFromCallVa;
    }
    return nullptr;
}
#endif
#endif

#ifdef FO2_RUST_PHYSICS
extern "C" unsigned fo2RustBytes() {
    return memory && guestThreadId == 1 ? memory->size : 0;
}
extern "C" int fo2RustRegion(unsigned va, unsigned len, int write) {
    return write ? memory->writable(va,len) : memory->sceneReadable(va,len);
}
#endif
