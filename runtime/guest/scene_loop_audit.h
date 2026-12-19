#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <array>
#include <tuple>

namespace fo2guest {
// Write before the owned sorter throws, even if the audit window is incomplete.
inline void reportGroupFailure(unsigned view,unsigned pass,unsigned slot,unsigned material,
                               const char* route,const char* reason,uintptr_t target,
                               unsigned long long upload,bool started) {
    std::fprintf(stderr,"[FO2 GROUP FAILURE] view=%u pass=%08x slot=%u material=%08x route=%s target=%llx upload=%llu started=%u reason=%s\n",
                 view,pass,slot,material,route,(unsigned long long)target,upload,unsigned(started),reason);
    std::fflush(stderr);
}

// Producer only. A guest loop can submit many native draw ranges or none.
// Keep their counts independent and report only complete camera windows.
struct SceneLoopAudit {
    using Key=std::tuple<uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,const char*>;
    std::map<Key,unsigned> loops;
    std::map<std::pair<unsigned,const char*>,unsigned> submissions;
    std::map<std::tuple<uint32_t,uint32_t,bool>,unsigned> ranges;
    using Chain=std::array<uintptr_t,6>;
    std::map<std::tuple<unsigned,uintptr_t,Chain>,unsigned> callers;
    std::map<uintptr_t,unsigned> targets;
    // The host cleanup token lives only inside NFS_RT_SCOPE. Slot 20 means
    // unresolved material, 21 means outside both material loops. Save the
    // outer slot alongside the program so nested groups restore both.
    unsigned slot=21;
    uint32_t exchange(uint32_t token,uint32_t previous) {
        const auto saved=((slot+1)<<16)|previous;
        slot=token>>16 ? (token>>16)-1 : 20;
        return saved;
    }
    unsigned frames=0,window=0;
    bool active=false;

    // Counts for the same complete windows as the loop totals. Calls to
    // lifted code and word reads from native records are different units.
    struct Dependencies {
        unsigned detail=0,billboard=0,detailRecords=0,detailQuads=0,detailBatches=0,guestGroups=0,rtNodes=0,quads=0,rtLists=0,rtDraws=0;
        unsigned overlayUploads=0,overlayQuads=0,overlayInputs=0,flareInputs=0,overlayRaw=0,overlayRects=0;
        unsigned meshInputs=0,meshBegins=0,meshEnds=0,meshDraws=0;
        unsigned plannedBegins=0,plannedEnds=0,plannedDraws=0;
        std::array<unsigned,5> flareStages{};
        unsigned flareMismatch=0,flareDimVerified=0;
        unsigned mapPaused=0,mapRequests=0,mapMismatch=0;
    } dependencies;

    // Compare each camera independently. A missing upload must not cancel
    // out a duplicate in the next view of the same 120-frame window.
    unsigned flareDecisions=0,flareVisible=0,previousFlareInputs=0,flareQueued=0;
    unsigned flareQuads=0,flareBright=0;
    void flareDecision(unsigned stage,unsigned expected,unsigned count,unsigned peak,unsigned bright) {
        ++flareDecisions;
        if (stage<dependencies.flareStages.size()) ++dependencies.flareStages[stage];
        else ++dependencies.flareMismatch;
        flareBright+=bright;
        const bool complete=expected && count==expected;
        if (stage==3) {
            if (complete && peak<=1 && !bright) ++dependencies.flareDimVerified;
            else ++dependencies.flareMismatch;
            std::fprintf(stderr,"[FO2 FLARE DIM] view=%u expected=%u count=%u peak=%u bright=%u\n",
                         window*120+frames+1,expected,count,peak,bright);
        } else if (stage==4) {
            ++flareVisible;
            if (!complete || peak<=1 || !bright || bright>count) ++dependencies.flareMismatch;
        } else if (expected || count || peak || bright) ++dependencies.flareMismatch;
    }

    const bool traceProjectors=std::getenv("FO2_AUDIT_PROJECTORS")!=nullptr;
    unsigned projectionDraws[2]{};
    bool paused=false;
    unsigned mapInputs=0,mapQueued=0;
    void boundary() {
        if (!active) return;
        active=false;
        if (traceProjectors) {
            std::fprintf(stderr,"[FO2 PROJECTOR DRAWS] view=%u shadow=%u modulate=%u\n",
                         window*120+frames+1,projectionDraws[0],projectionDraws[1]);
            projectionDraws[0]=projectionDraws[1]=0;
        }
        // A menu flag can still be set while the first HUD is visible.
        // Count only views where the game actually withheld the map.
        if (paused && !mapInputs) ++dependencies.mapPaused;
        dependencies.mapRequests+=mapInputs;
        if (mapInputs!=mapQueued || mapInputs>1) ++dependencies.mapMismatch;
        mapInputs=mapQueued=0;
        if (flareDecisions!=1 || flareVisible!=dependencies.flareInputs-previousFlareInputs ||
            flareVisible!=flareQueued || flareBright!=flareQuads)
            ++dependencies.flareMismatch;
        previousFlareInputs=dependencies.flareInputs;
        flareDecisions=flareVisible=flareQueued=flareBright=flareQuads=0;
        if (++frames<120) return;
        unsigned calls=0,draws=0;
        for (auto& [key,count]:loops) {
            auto [va,slot,shader,family,blend,result]=key;
            std::fprintf(stderr,"[FO2 LOOP] va=%08x slot=%u shader=%u family=%u blend=%u result=%s count=%u\n",
                         va,slot,shader,family,blend,result,count);
            calls+=count;
        }
        for (const auto& [key,count]:callers) {
            const auto& [program,target,chain]=key;
            unsigned id=target ? targets.emplace(target,unsigned(targets.size()+1)).first->second : 0;
            std::fprintf(stderr,"[FO2 CALLER] program=%u target=%u count=%u stack=%llx,%llx,%llx,%llx,%llx,%llx\n",
                program,id,count,(unsigned long long)chain[0],(unsigned long long)chain[1],
                (unsigned long long)chain[2],(unsigned long long)chain[3],
                (unsigned long long)chain[4],(unsigned long long)chain[5]);
        }
        callers.clear();
        for (const auto& [key,count]:submissions)
            std::fprintf(stderr,"[FO2 GROUP ROUTE] slot=%u route=%s count=%u\n",key.first,key.second,count);
        submissions.clear();
        for (auto& [key,count]:ranges) {
            auto [scope,program,accepted]=key;
            std::fprintf(stderr,"[FO2 RANGE] scope=%u program=%u accepted=%d count=%u\n",
                         scope,program,int(accepted),count);
            draws+=count;
        }
        std::fprintf(stderr,"[FO2 DEPENDENCIES] window=%u detail=%u billboard=%u detailRecords=%u detailQuads=%u detailBatches=%u guestGroups=%u rtNodes=%u quads=%u rtLists=%u rtDraws=%u overlayUploads=%u overlayQuads=%u overlayInputs=%u flareInputs=%u overlayRaw=%u overlayRects=%u meshInputs=%u meshBegins=%u meshEnds=%u meshDraws=%u plannedBegins=%u plannedEnds=%u plannedDraws=%u flareDepth=%u flareDisabled=%u flareEmpty=%u flareDim=%u flareVisible=%u flareMismatch=%u flareDimVerified=%u mapPaused=%u mapRequests=%u mapMismatch=%u\n",
            window+1,dependencies.detail,dependencies.billboard,dependencies.detailRecords,
            dependencies.detailQuads,dependencies.detailBatches,
            dependencies.guestGroups,dependencies.rtNodes,dependencies.quads,dependencies.rtLists,dependencies.rtDraws,
            dependencies.overlayUploads,dependencies.overlayQuads,dependencies.overlayInputs,dependencies.flareInputs,
            dependencies.overlayRaw,dependencies.overlayRects,
            dependencies.meshInputs,dependencies.meshBegins,dependencies.meshEnds,dependencies.meshDraws,
            dependencies.plannedBegins,dependencies.plannedEnds,dependencies.plannedDraws,
            dependencies.flareStages[0],dependencies.flareStages[1],dependencies.flareStages[2],
            dependencies.flareStages[3],dependencies.flareStages[4],dependencies.flareMismatch,dependencies.flareDimVerified,
            dependencies.mapPaused,dependencies.mapRequests,dependencies.mapMismatch);
        dependencies={};
        previousFlareInputs=0;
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
