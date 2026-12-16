#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <tuple>

namespace fo2guest {
// Producer only. A guest loop can submit many native draw ranges or none.
// Keep their counts independent and report only complete camera windows.
struct SceneLoopAudit {
    using Key=std::tuple<uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,const char*>;
    std::map<Key,unsigned> loops;
    std::map<std::tuple<uint32_t,uint32_t,bool>,unsigned> ranges;
    // The host cleanup token lives only inside NFS_RT_SCOPE. Slot 20 means
    // unresolved material, 21 means outside the 557060 scope. Save the
    // outer slot alongside the program so nested groups restore both.
    unsigned slot=21;
    uint32_t exchange(uint32_t token,uint32_t previous) {
        const auto saved=((slot+1)<<16)|previous;
        slot=token>>16 ? (token>>16)-1 : 20;
        return saved;
    }
    unsigned frames=0,window=0;
    bool active=false;

    void boundary() {
        if (!active) return;
        active=false;
        if (++frames<120) return;
        unsigned calls=0,draws=0;
        for (auto& [key,count]:loops) {
            auto [va,slot,shader,family,blend,result]=key;
            std::fprintf(stderr,"[FO2 LOOP] va=%08x slot=%u shader=%u family=%u blend=%u result=%s count=%u\n",
                         va,slot,shader,family,blend,result,count);
            calls+=count;
        }
        for (auto& [key,count]:ranges) {
            auto [scope,program,accepted]=key;
            std::fprintf(stderr,"[FO2 RANGE] scope=%u program=%u accepted=%d count=%u\n",
                         scope,program,int(accepted),count);
            draws+=count;
        }
        std::fprintf(stderr,"[FO2 LOOP WINDOW] id=%u frames=%u calls=%u ranges=%u\n",++window,frames,calls,draws);
        frames=0;
        loops.clear();
        ranges.clear();
    }
};

inline SceneLoopAudit* sceneAudit() {
    static const bool enabled=std::getenv("FO2_AUDIT_LOOPS")!=nullptr;
    if (!enabled) return nullptr;
    static thread_local SceneLoopAudit audit;
    return &audit;
}
}
