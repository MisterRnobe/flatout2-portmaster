#pragma once
#include "texture_path.h"
#include <chrono>
#include <cstdio>
#include <zlib.h>

namespace fo2content {
// FTX2 is a validated slice of an existing archive. Only the cooker
// interprets the archive index and DDS layout.
inline std::optional<TextureChain> readBlockPath(Pack& pack,std::string path,const char* root,bool astc=false) {
    if (!root || !*root || !normalizeTexturePath(path)) return {};
    const auto id=pack.fingerprint(path.data(),path.size());
    const auto data=pack.read({BlockPath,0,0,0,id},76+1023+255);
    if (data.size()<76 || std::memcmp(data.data(),"FTX2",4)) return {};
    uint32_t header[10];
    std::memcpy(header,data.data()+4,sizeof header);
    auto [mode,w,h,count,length,n,flags,offset,stored,raw]=header;
    if (length!=path.size() || !n || n>255 || data.size()!=76+length+n ||
        std::memcmp(data.data()+76,path.data(),length) || flags>1 || offset<24 ||
        !stored || stored>(32u<<20) || raw>(32u<<20) || (!flags && stored!=raw) ||
        (mode!=1 && mode!=3 && mode!=5) || std::min(w,h)<4 || std::max(w,h)<=128 ||
        std::max(w,h)>4096 || (w&(w-1)) || (h&(h-1))) return {};
    std::string name(reinterpret_cast<const char*>(data.data()+76+length),n);
    auto lower=name;
    if (name.find_first_of("/\\:")!=std::string::npos || !normalizeTexturePath(lower) ||
        n<4 || lower.compare(n-4,4,".bfs")) return {};
    unsigned full=1;
    for (auto side=std::max(w,h);side>1;side>>=1) ++full;
    if (count!=1 && count!=full) return {};
    size_t expected=128;
    for (unsigned i=0;i<count;++i)
        expected+=std::max(1u,w>>(i+2))*std::max(1u,h>>(i+2))*(mode==1 ? 8 : 16);
    if (expected!=raw) return {};
    TextureChain result{mode,w,h,{}};
    Digest source;
    std::memcpy(source.data(),data.data()+44,source.size());
    if (astc) {
        const size_t total=(expected-128)*(mode==1 ? 2 : 1);
        auto payload=pack.read({Astc4x4,mode,w,h,source},total);
        if (payload.size()!=total) return {};
        size_t start=0;
        for (unsigned i=0;i<count;++i) {
            const size_t n=std::max(1u,w>>(i+2))*std::max(1u,h>>(i+2))*16;
            result.astc.emplace_back(payload.begin()+start,payload.begin()+start+n);
            start+=n;
        }
    }
    using Clock=std::chrono::steady_clock;
    static const bool trace=std::getenv("FO2_CONTENT_TRACE")!=nullptr;
    auto stamp=[] { return trace ? Clock::now() : Clock::time_point{}; };
    const auto start=stamp();
    // Hot payloads are byte-identical to inflated DDS spans. Pack::read
    // verifies the source digest. Older or damaged packs use the BFS route.
    Bytes bytes;
    if (flags) bytes=pack.read({HotDDS,0,0,0,source},raw);
    const bool hot=bytes.size()==raw;
    auto loaded=start,inflated=start;
    if (!hot) {
        bytes.resize(stored);
        if (!pack.readArchive(std::string(root)+"/"+name,offset,bytes)) return {};
        loaded=stamp();
        if (flags) {
            Bytes decoded(raw);
            uLongf dst=raw,src=stored;
            if (uncompress2(decoded.data(),&dst,bytes.data(),&src)!=Z_OK || dst!=raw || src!=stored) return {};
            bytes.swap(decoded);
        }
        inflated=stamp();
        if (pack.fingerprint(bytes.data(),bytes.size())!=source) return {};
    }
    const auto verified=stamp();
    size_t pos=128;
    for (unsigned i=0;i<count;++i) {
        size_t size=std::max(1u,w>>(i+2))*std::max(1u,h>>(i+2))*(mode==1 ? 8 : 16);
        result.levels.push_back({Bytes(bytes.begin()+pos,bytes.begin()+pos+size),{}});
        pos+=size;
    }
    if (trace) {
        auto us=[](Clock::duration d) -> long long {
            return std::chrono::duration_cast<std::chrono::microseconds>(d).count();
        };
        if (hot)
            std::fprintf(stderr,"[FO2 HOT DDS] raw=%u read_sha_us=%lld split_us=%lld path=%s\n",
                         raw,us(verified-start),us(stamp()-verified),path.c_str());
        else
            std::fprintf(stderr,"[FO2 BFS TEXTURE] stored=%u raw=%u compressed=%u read_us=%lld inflate_us=%lld sha_us=%lld split_us=%lld path=%s\n",
                     stored,raw,flags,us(loaded-start),flags ? us(inflated-loaded) : 0LL,
                     us(verified-inflated),us(stamp()-verified),path.c_str());
    }
    return result;
}
}
