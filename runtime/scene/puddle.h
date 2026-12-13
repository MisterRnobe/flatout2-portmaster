#pragma once
#include "live.h"
#include <map>

namespace fo2scene {
inline bool nativePuddles() {
    static const bool enabled=[] {
        auto on=[](const char* key) {auto s=std::getenv(key);return s && !std::strcmp(s,"1");};
        auto off=[](const char* key) {auto s=std::getenv(key);return s && !std::strcmp(s,"0");};
        auto debug=std::getenv("FO2_SCENE_SHADOWS");
        return on("FO2_SCENE_HDR") && !off("FO2_SCENE_UNIFIED") && !off("FO2_SCENE_PUDDLES") &&
            (!debug || !std::strcmp(debug,"0") || !std::strcmp(debug,"1")) &&
            bodyModeSupported(std::getenv("FO2_REFLECTION_MODE"),std::getenv("FO2_DEBUG_VIEW"));
    }();
    return enabled;
}
// Static window meshes also include glass. Require a broad, nearly level
// patch with upward normals before replacing any draw in the material group.
inline Snapshot puddleVertices(const Item& item) {
    auto& m=item.mesh;
    if (m.world!=identity || m.stride!=36 || m.uvOffset!=28 || !item.valid() ||
        m.vertices>8192 || m.triangles>16384) return {};
    auto box=bounds(item);
    if (box.hi[1]-box.lo[1]>.5f || box.hi[0]-box.lo[0]<2 || box.hi[2]-box.lo[2]<2) return {};
    auto src=item.vertices().data()+size_t(item.first())*m.stride;
    // Weld UV seams before detecting open edges. Work on a private copy
    // because several surfaces can share a guest vertex buffer.
    std::map<std::array<int,3>,unsigned> points;
    std::vector<unsigned> weld(m.vertices);
    for (unsigned i=0;i<m.vertices;++i) {
        float v[6];
        std::memcpy(v,src+i*m.stride,sizeof v);
        for (auto x:v) if (!std::isfinite(x) || std::abs(x)>100000.f) return {};
        if (v[4]<.9f || v[4]>1.1f || std::abs(v[3])>.35f || std::abs(v[5])>.35f) return {};
        std::array<int,3> key{};
        for (unsigned j=0;j<3;++j) key[j]=int(std::round(v[j]*1000.f));
        weld[i]=points.emplace(key,i).first->second;
    }
    std::unordered_map<unsigned,unsigned> edges;
    auto edge=[&](unsigned a,unsigned b){++edges[(std::min(a,b)<<16)|std::max(a,b)];};
    auto index=[&](unsigned i){
        uint16_t x;
        std::memcpy(&x,item.indices().data()+2*(m.start+i),2);
        return weld[x-m.minimum];
    };
    for (unsigned t=0;t<m.triangles;++t) {
        unsigned i=m.strip?t:3*t,a=index(i),b=index(i+1),c=index(i+2);
        if (a==b || b==c || c==a) continue;
        edge(a,b);edge(b,c);edge(c,a);
    }
    if (edges.empty()) return {};
    std::vector<bool> rim(m.vertices);
    for (auto [key,count]:edges) if (count==1) rim[key>>16]=rim[key&65535]=true;
    auto out=std::make_shared<Resource>();
    out->bytes.assign(src,src+m.vertices*m.stride);
    unsigned inside=0;
    for (unsigned i=0;i<m.vertices;++i) {
        bool inner=!rim[weld[i]];
        inside+=inner;
        out->bytes[i*m.stride+27]=inner?255:0;
    }
    return inside ? out : Snapshot{};
}
struct PuddleCache {
    struct Entry {
        std::weak_ptr<const Resource> vb,ib;
        uint64_t vr,ir;
        std::array<unsigned,6> range;
        Snapshot prepared;
    };
    std::unordered_map<uint32_t,Entry> entries;
    bool prepare(Item& item,uint32_t object) {
        auto& m=item.mesh;
        if (!item.vertex || !item.index || item.vertex->dynamic || item.index->dynamic ||
            !m.vb || !m.ib || m.world!=identity || m.stride!=36 || m.uvOffset!=28) return false;
        std::array<unsigned,6> range{item.first(),m.vertices,m.minimum,m.start,item.count(),m.strip};
        if (entries.size()>=64 && !entries.count(object)) entries.clear();
        auto& e=entries[object];
        if (e.vb.lock()!=item.vertex || e.ib.lock()!=item.index || e.range!=range ||
            e.vr!=item.vertex->revision || e.ir!=item.index->revision)
            e={item.vertex,item.index,item.vertex->revision,item.index->revision,range,puddleVertices(item)};
        if (!e.prepared) return false;
        item.vertex=e.prepared;
        m.vb=m.base=0; // compact snapshot starts at zero, shader still subtracts minimum
        return true;
    }
};
}
