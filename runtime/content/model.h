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

struct StreamInfo {
    uint32_t type,stride,layout,count;
    Digest digest;
    Key key() const { return {type,stride,layout,count,digest}; }
    uint32_t size() const { return stride*count; }
};
struct ModelInfo {
    uint32_t materialCount;
    std::vector<StreamInfo> streams;
    std::vector<Surface> surfaces;
};

// FAC1 stores element offsets. Indices are absolute within the vertex
// stream, so firstVertex is a bounds check, not a second base vertex.
inline std::optional<ModelInfo> describeModel(Pack& pack,const Digest& source) {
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
    ModelInfo model{materials,{},{}};
    size_t pos=12, budget=32u<<20;
    for (unsigned i=0;i<streams;++i,pos+=48) {
        const auto type=u32(pos),stride=u32(pos+4),layout=u32(pos+8),count=u32(pos+12);
        if (type==Vertices) {
            if (!((stride==12 && layout==2) || (stride==32 && layout==0x112) || (stride==36 && layout==0x152))) return {};
        } else if (type!=Indices || stride!=2 || layout) return {};
        if (!count || count>budget/stride) return {};
        Digest digest;
        std::memcpy(digest.data(),data.data()+pos+16,digest.size());
        StreamInfo info{type,stride,layout,count,digest};
        if (!pack.hasStream(info.key())) return {};
        budget-=info.size();
        model.streams.push_back(info);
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
        model.surfaces.push_back({mat,vb,first,nv,ib,start,ni,strip!=0});
    }
    return model;
}

// The standalone reader also validates every index. The scene path has
// already validated the live indices in Item::valid before binding.
inline std::optional<Model> readModel(Pack& pack,const Digest& source) {
    auto info=describeModel(pack,source);
    if (!info) return {};
    Model model{info->materialCount,{},std::move(info->surfaces)};
    for (const auto& stream:info->streams) {
        auto bytes=pack.read(stream.key(),stream.size());
        if (bytes.size()!=stream.size()) return {};
        model.streams.push_back({stream.type,stream.stride,stream.layout,stream.count,std::move(bytes)});
    }
    for (const auto& surface:model.surfaces) {
        const auto& bytes=model.streams[surface.indexStream].bytes;
        for (size_t j=surface.firstIndex;j<surface.firstIndex+surface.indexCount;++j) {
            uint16_t index;
            std::memcpy(&index,bytes.data()+2*j,2);
            if (index<surface.firstVertex || index-surface.firstVertex>=surface.vertexCount) return {};
        }
    }
    return model;
}

// Index descriptors once. A single index stream can serve multiple skins
// and multiple models. No vertex or index payloads are read here.
class ModelIndex {
public:
    struct Part { Surface range; StreamInfo vertices; };
    using Parts=std::vector<Part>;
private:
    std::map<std::pair<size_t,Digest>,Parts> parts;
public:
    explicit ModelIndex(Pack& pack) {
        for (const auto& source:pack.modelSources()) {
            auto info=describeModel(pack,source);
            if (!info) continue;
            for (const auto& s:info->surfaces) {
                const auto& ib=info->streams[s.indexStream];
                parts[{ib.size(),ib.digest}].push_back({s,info->streams[s.vertexStream]});
            }
        }
    }
    const Parts* find(size_t size,const Digest& id) const {
        auto it=parts.find({size,id});
        return it==parts.end() ? nullptr : &it->second;
    }
};
}
