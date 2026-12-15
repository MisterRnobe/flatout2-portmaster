#pragma once
#include "asset_pack.h"
#include <optional>
#include <utility>

namespace fo2content {
// Immutable source geometry. Each vehicle instance owns its damage updates,
// world transforms and material bindings separately.
struct Stream {
    uint32_t type, stride, layout, count;
    Bytes bytes;
};
struct Surface {
    uint32_t material, vertexStream, firstVertex, vertexCount;
    uint32_t indexStream, firstIndex, indexCount;
    bool strip;
};
struct Model {
    uint32_t materialCount;
    std::vector<Stream> streams;
    std::vector<Surface> surfaces;
};

// Reverse lookup for games that publish a GPU index stream instead of a
// model identifier. Read just the descriptors until an actual stream hits.
class ModelIndex {
    std::map<std::pair<size_t,Digest>,std::vector<Digest>> sources;
public:
    explicit ModelIndex(Pack& pack) {
        for (const auto& source:pack.modelSources()) {
            auto bytes=pack.read({Mesh,0,0,0,source},12+48*256+32*4096);
            if (bytes.size()<12) continue;
            uint32_t count;
            std::memcpy(&count,bytes.data(),4);
            if (count>256 || bytes.size()<12+48*count) continue;
            for (unsigned i=0;i<count;++i) {
                auto p=bytes.data()+12+48*i;
                uint32_t fields[4];
                std::memcpy(fields,p,16);
                if (fields[0]!=Indices || fields[1]!=2 || fields[2] ||
                    !fields[3] || fields[3]>(16u<<20)) continue;
                Digest id;
                std::memcpy(id.data(),p+16,id.size());
                auto& list=sources[{2u*fields[3],id}];
                if (list.empty() || list.back()!=source) list.push_back(source);
            }
        }
    }
    const std::vector<Digest>* find(const Pack& pack,const Bytes& indices) const {
        auto it=sources.lower_bound({indices.size(),{}});
        if (it==sources.end() || it->first.first!=indices.size()) return nullptr;
        it=sources.find({indices.size(),pack.fingerprint(indices.data(),indices.size())});
        return it==sources.end() ? nullptr : &it->second;
    }
};

// FAC1 stores element offsets. Indices are absolute within the vertex
// stream, so firstVertex is a bounds check, not a second base vertex.
inline std::optional<Model> readModel(Pack& pack,const Digest& source) {
    auto data=pack.read({Mesh,0,0,0,source},12+48*256+32*4096);
    if (data.size()<12) return {};
    auto u32=[&](size_t offset) {
        uint32_t value;
        std::memcpy(&value,data.data()+offset,4);
        return value;
    };
    const auto streams=u32(0),surfaces=u32(4),materials=u32(8);
    if (!streams || streams>256 || !surfaces || surfaces>4096 || !materials || materials>1024 ||
        data.size()!=12+48*streams+32*surfaces) return {};
    Model model{materials,{},{}};
    size_t pos=12, budget=32u<<20;
    for (unsigned i=0;i<streams;++i,pos+=48) {
        const auto type=u32(pos),stride=u32(pos+4),layout=u32(pos+8),count=u32(pos+12);
        if (type==Vertices) {
            if (!((stride==12 && layout==2) || (stride==32 && layout==0x112) || (stride==36 && layout==0x152))) return {};
        } else if (type!=Indices || stride!=2 || layout) return {};
        if (!count || count>budget/stride) return {};
        Digest digest;
        std::memcpy(digest.data(),data.data()+pos+16,digest.size());
        auto bytes=pack.read({type,stride,layout,count,digest},stride*count);
        if (bytes.size()!=stride*count) return {};
        budget-=bytes.size();
        model.streams.push_back({type,stride,layout,count,std::move(bytes)});
    }
    for (unsigned i=0;i<surfaces;++i,pos+=32) {
        const auto mat=u32(pos),vb=u32(pos+4),first=u32(pos+8),nv=u32(pos+12);
        const auto ib=u32(pos+16),start=u32(pos+20),ni=u32(pos+24),strip=u32(pos+28);
        if (mat>=materials || vb>=streams || ib>=streams || strip>1 ||
            !nv || ni<3 || (!strip && ni%3)) return {};
        const auto& v=model.streams[vb];
        const auto& idx=model.streams[ib];
        if (v.type!=Vertices || idx.type!=Indices || first>=v.count || nv>v.count-first ||
            start>=idx.count || ni>idx.count-start) return {};
        for (size_t j=start;j<start+ni;++j) {
            uint16_t index;
            std::memcpy(&index,idx.bytes.data()+2*j,2);
            if (index<first || index-first>=nv) return {};
        }
        model.surfaces.push_back({mat,vb,first,nv,ib,start,ni,strip!=0});
    }
    return model;
}
}
