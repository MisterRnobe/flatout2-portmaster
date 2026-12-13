#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <tuple>
#include <string>

namespace fo2scene::strict {
inline bool requested() {
#ifdef FO2_NATIVE_ONLY
    return true;
#else
    static const bool on=[] {
        const auto* value=std::getenv("FO2_NATIVE_STRICT");
        return value && !std::strcmp(value,"1");
    }();
    return on;
#endif
}
inline bool applies(bool native,bool racing,bool rt) {
    return native && racing && !rt;
}

// Diagnostic tags only. These PC pixel programs also appear outside the
// HDR chain. Never use the tag to accept a draw or exclude it from totals.
inline bool postCandidate(unsigned stride,uint64_t vs,uint64_t ps) {
    if (vs) return false;
    if (stride==24)
        return ps==0x10ded902ac423d66ull || ps==0x0342a50a518a255dull || ps==0x201e8847047ba727ull ||
               ps==0x3d3117452ea5110eull; // Bloom downsample, translated PS 3244aba26dabdcc1.
    if (stride==48)
        return ps==0x4391cfcde95e00c0ull || ps==0xc5fb91abcfdce988ull ||
               ps==0x7023f99f7704039dull || ps==0x2b6a47d5c8c4d5d7ull;
    return false;
}

// Keep bounded diagnostics even if the caller generates unique shader IDs.
// Report each new signature immediately, including short races and crashes.
struct Window {
    using Key=std::tuple<std::string,uint32_t,uint32_t,uint64_t,uint64_t,uint32_t>;
    std::map<Key,uint64_t> counts;
    uint64_t dropped=0,overflow=0,post=0;
    unsigned frames=0;
    void reject(unsigned frame,const char* why,unsigned group,unsigned stride,uint64_t vs,uint64_t ps,
                unsigned flags,FILE* out=stderr) {
        ++dropped;
        const bool candidate=postCandidate(stride,vs,ps);
        if (candidate) ++post;
        Key key{why,group,stride,vs,ps,flags};
        if (counts.size()>=64 && !counts.count(key)) { ++overflow; return; }
        if (++counts[key]==1)
            std::fprintf(out,"[FO2 STRICT DROP] frame=%u reason=%s group=%u stride=%u vs=%016llx ps=%016llx flags=%02x post_candidate=%d\n",
                frame,why,group,stride,(unsigned long long)vs,(unsigned long long)ps,flags,int(candidate));
    }
    void present(unsigned frame,bool active,FILE* out=stderr) {
        if (active && ++frames<120) return;
        if (!frames && !dropped) return;
        std::fprintf(out,"[FO2 STRICT] frame=%u frames=%u dropped=%llu signatures=%zu overflow=%llu post_candidates=%llu\n",
            frame,frames,(unsigned long long)dropped,counts.size(),(unsigned long long)overflow,(unsigned long long)post);
        counts.clear();
        frames=0;
        dropped=overflow=post=0;
    }
};
inline thread_local Window window;
}
