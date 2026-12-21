#pragma once
#include "asset_pack.h"
#include <cmath>
#include <optional>

namespace fo2content {
// FTG1 references the resident vertex and index streams by content.
// No game addresses or backend handles are persisted.
struct TrackStream {
    uint32_t kind,count,stride,layout;
    Digest digest;
};
struct TrackDraw {
    uint32_t material,vb,first,vertices,ib,start,indices,strip;
    float lo[3],hi[3];
};
struct TrackGeometryTable {
    std::vector<TrackStream> streams;
    std::vector<TrackDraw> draws;
};

inline std::optional<TrackGeometryTable> readTrack(Pack& pack,uint32_t count,uint32_t fixed,
                                                   const Digest& anchor) {
    static_assert(sizeof(TrackStream)==48 && sizeof(TrackDraw)==56);
    if (!fixed || fixed>count || count>65536) return {};
    auto bytes=pack.read({TrackGeometry,count,fixed,0,anchor},20+48*256+56*count);
    if (bytes.size()<20 || std::memcmp(bytes.data(),"FTG1",4)) return {};
    uint32_t header[4];
    std::memcpy(header,bytes.data()+4,sizeof header);
    const auto [streams,surfaces,statics,materials]=header;
    if (!streams || streams>256 || count!=surfaces || fixed!=statics || !materials ||
        materials>1024 || bytes.size()!=20+48*streams+56*count) return {};
    TrackGeometryTable result;
    result.streams.resize(streams);
    result.draws.resize(count);
    std::memcpy(result.streams.data(),bytes.data()+20,48*streams);
    std::memcpy(result.draws.data(),bytes.data()+20+48*streams,56*count);
    for (const auto& s:result.streams) {
        if (!s.count || s.count>65535) return {};
        if (s.kind==1) {
            if (!((s.layout==0x102 && s.stride==20) || (s.layout==0x142 && s.stride==24) ||
                  (s.layout==0x112 && s.stride==32) || (s.layout==0x152 && s.stride==36) ||
                  (s.layout==0x202 && s.stride==28) || (s.layout==0x212 && s.stride==40))) return {};
        } else if (s.layout || !((s.kind==2 && s.stride==2) || (s.kind==3 && s.stride==28))) return {};
    }
    const TrackDraw empty{};
    for (unsigned i=0;i<count;++i) {
        const auto& d=result.draws[i];
        if (i && !std::memcmp(&d,&empty,sizeof d)) continue; // billboard
        if (d.vb>=streams || d.ib>=streams || d.material>=materials ||
            !d.vertices || d.indices<3 || d.strip>1 || (!d.strip && d.indices%3)) return {};
        const auto& v=result.streams[d.vb];
        const auto& idx=result.streams[d.ib];
        if (v.kind!=1 || idx.kind!=2 || d.first>=v.count || d.vertices>v.count-d.first ||
            d.start>=idx.count || d.indices>idx.count-d.start || (!i && idx.digest!=anchor)) return {};
        for (unsigned j=0;j<3;++j)
            if (!std::isfinite(d.lo[j]) || !std::isfinite(d.hi[j]) || d.lo[j]>d.hi[j]) return {};
    }
    return result;
}
}
