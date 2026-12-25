#pragma once
#include "../host/frame_pipeline.h"
#include <atomic>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>

// Test player only. Always keep the normal byte comparison as the authority.
namespace fo2streamcost {
using fo2host::pipeline::now;
using fo2host::pipeline::Tick;
struct Counts {
    unsigned calls=0,comparisons=0,equal=0,bytes=0;
    Tick elapsed=0,compare=0,empty=0;
};
struct Range {
    uintptr_t start=0;
    size_t size=0;
};
inline Range interior(uintptr_t address,size_t n,size_t page) {
    if (!page || (page&(page-1)) || !n || n>UINTPTR_MAX-address) return {};
    auto skip=(-address)&(page-1);
    if (skip>=n) return {};
    return {address+skip,(n-skip)&~(page-1)};
}
struct Probe {
    unsigned frame=0,slot=0,chosen=0,candidates=0,seed=713;
    Counts match,resolve;
    Range next;
    size_t page=size_t(sysconf(_SC_PAGESIZE));
    void sample(const void* data,size_t n) {
        if (frame<640 || frame>=1040) return;
        auto r=interior(reinterpret_cast<uintptr_t>(data),n,page);
        if (!r.size || r.size>65536) return;
        seed=seed*1664525u+1013904223u;
        if ((uint64_t(seed)*++candidates)>>32) return;
        next=r;
        chosen=slot;
    }
};
inline Probe& local() { static thread_local Probe p; return p; }
struct Timing {
    Counts& c;
    Tick start;
    Timing(Counts& counts):c(counts),start(now()) { ++c.calls; }
    ~Timing() { c.elapsed+=now()-start; }
    bool same(const void* a,const void* b,size_t n) {
        auto begin=now();
        bool result=!n || std::memcmp(a,b,n)==0;
        auto end=now();
        c.empty+=now()-end;
        c.compare+=end-begin;
        ++c.comparisons;
        c.equal+=result;
        c.bytes+=n;
        return result;
    }
};
// On the single test producer, watch only pages wholly inside one vertex
// stream. Restore the complete sampled range at its first write. Unrelated
// faults always go to the existing crash reporter.
static_assert(std::atomic<uintptr_t>::is_always_lock_free);
static_assert(std::atomic<unsigned>::is_always_lock_free);
inline std::atomic<uintptr_t> armed{0};
inline std::atomic<unsigned> length{0},written{0};
inline bool fault(uintptr_t address) {
    auto first=armed.load(std::memory_order_acquire);
    auto n=length.load(std::memory_order_relaxed);
    if (!first || address-first>=n) return false;
    if (mprotect(reinterpret_cast<void*>(first),n,PROT_READ|PROT_WRITE)) return false;
    written.store(1,std::memory_order_release);
    return true;
}
inline unsigned char before[65536];
inline void finishWatch(unsigned frame,unsigned slot) {
    auto a=armed.load();
    if (!a) return;
    auto n=length.load();
    auto data=reinterpret_cast<void*>(a);
    auto start=now();
    if (mprotect(data,n,PROT_READ|PROT_WRITE)) std::abort();
    armed.store(0);
    auto cost=now()-start;
    bool changed=std::memcmp(data,before,n)!=0;
    std::fprintf(stderr,"[STREAM WATCH] frame=%u slot=%u size=%u write=%u changed=%u restore=%lld\n",
                 frame,slot,n,written.load(),unsigned(changed),cost);
}
inline bool arm(Range range, unsigned frame,unsigned slot) {
    if (!range.size || range.size>sizeof before || armed.load()) return false;
    auto data=reinterpret_cast<void*>(range.start);
    std::memcpy(before,data,range.size);
    written.store(0);
    length.store(range.size);
    armed.store(range.start);
    auto start=now();
    if (mprotect(data,range.size,PROT_READ)) { armed.store(0); return false; }
    auto cost=now()-start;
    std::fprintf(stderr,"[STREAM ARM] frame=%u slot=%u size=%u ns=%lld\n",
                 frame,slot,unsigned(range.size),cost);
    return true;
}
template<class Memory>
void boundary(Memory& memory,bool visible) {
    auto& p=local();
    static unsigned slot=0;
    finishWatch(p.frame,slot);
    if (p.frame>=160 && p.frame<640 && visible) {
        auto log=[&](char side,const Counts& c) {
            std::fprintf(stderr,"[STREAM COST] frame=%u path=%c calls=%u comparisons=%u equal=%u bytes=%u total=%lld compare=%lld empty=%lld\n",
                p.frame,side,c.calls,c.comparisons,c.equal,c.bytes,c.elapsed,c.compare,c.empty);
        };
        log('M',p.match); log('R',p.resolve);
    }
    if (visible && p.next.size) {
        auto offset=p.next.start-reinterpret_cast<uintptr_t>(memory.base());
        slot=p.chosen;
        if (offset>UINT32_MAX || !memory.writable(uint32_t(offset),p.next.size) ||
            !arm(p.next,p.frame,slot)) std::fprintf(stderr,"[STREAM SKIP] frame=%u\n",p.frame);
    }
    p.next={}; p.candidates=0;
    p.match={}; p.resolve={};
    if (visible) ++p.frame;
}
}
