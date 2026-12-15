#pragma once
#include "model.h"
#include "model_materials.h"
#include "model_objects.h"
#include <algorithm>
#include <string>

namespace fo2content {
// Original file offsets are only needed at the guest boundary. The native
// loader owns each stream once and retains no contiguous copy of the file.
struct PreparedModel {
    struct StreamLayout : Stream {
        uint32_t offset;
        uint32_t headerSize() const { return type==Vertices ? 20 : 12; }
        uint32_t size() const { return count*stride; }
    };
    Bytes prefix,tail;
    uint32_t offset=0,tailOffset=0,materials=0;
    std::vector<StreamLayout> streams;
    std::vector<Surface> surfaces;
    std::vector<ModelMaterial> materialRows;
    ObjectTables objects;

    size_t size() const { return tailOffset+tail.size(); }

    // Visit exactly the requested bytes in file order. Headers are small
    // stack values, consumed immediately by the digest or guest reader.
    template<class Emit>
    bool visit(size_t pos,size_t length,Emit emit) const {
        if (pos>size() || length>size()-pos) return false;
        const size_t end=pos+length;
        auto part=[&](size_t base,const void* bytes,size_t n) {
            if (pos<base || pos>=end || pos>=base+n) return;
            const size_t stop=std::min(end,base+n);
            emit(static_cast<const uint8_t*>(bytes)+(pos-base),stop-pos);
            pos=stop;
        };
        part(0,prefix.data(),prefix.size());
        const uint32_t streamCount=streams.size(),surfaceCount=surfaces.size();
        part(prefix.size(),&streamCount,4);
        if (pos<offset-4) {
            for (const auto& s:streams) {
                if (pos>=end) break;
                if (pos>=s.offset+s.size()) continue;
                const uint32_t header[]={s.type==Vertices ? 1u : 2u,0,s.count,s.stride,s.layout};
                part(s.offset-s.headerSize(),header,s.headerSize());
                part(s.offset,s.bytes.data(),s.bytes.size());
            }
        }
        part(offset-4,&surfaceCount,4);
        if (pos>=offset && pos<end && pos<tailOffset) {
            for (size_t j=(pos-offset)/48;j<surfaces.size() && pos<end;++j) {
                const auto& s=surfaces[j];
                const auto& v=streams[s.vertexStream];
                const uint32_t fields[]={0,s.material,s.vertexCount,v.layout,
                    s.strip ? s.indexCount-2 : s.indexCount/3,s.strip ? 5u : 4u,
                    s.indexCount,2,s.vertexStream,s.firstVertex*v.stride,
                    s.indexStream,s.firstIndex*2};
                part(offset+48*j,fields,sizeof fields);
            }
        }
        part(tailOffset,tail.data(),tail.size());
        return pos==end;
    }

    bool read(size_t pos,void* dest,size_t length) const {
        if (length && !dest) return false;
        auto* out=static_cast<uint8_t*>(dest);
        return visit(pos,length,[&](const void* data,size_t n) {
            std::memcpy(out,data,n);
            out+=n;
        });
    }

    // Only expose words whose positions and values are known from the
    // verified tables. A missing optional index leaves ordinary reads intact.
    std::optional<uint32_t> scalar(size_t pos) const {
        if (pos>=size()) return {};
        if (pos==0 || pos==4) {
            if (materialRows.empty()) return {};
            return pos ? materials : 0x20000u;
        }
        if (pos==prefix.size()) return streams.size();
        if (pos==offset-4) return surfaces.size();
        if (pos<tailOffset || objects[0].empty()) return {};
        const size_t local=pos-tailOffset;
        size_t begin=0;
        for (const auto& rows:objects) {
            if (local==begin) return rows.size();
            begin=rows.empty() ? begin+4 : rows.back().end;
        }
        const auto& meshes=objects[1];
        auto it=std::lower_bound(meshes.begin(),meshes.end(),local+4,
            [](const ObjectRow& row,size_t target) { return row.links<target; });
        if (it!=meshes.end() && it->links==local+4) return it->refs.size();
        return {};
    }

    size_t windowSize(size_t pos) const {
        if (pos>=size()) return 0;
        if (!pos) return 8;
        if (scalar(pos)) return 4;
        return std::min<size_t>(0x4000,size()-pos);
    }
};

// The caller provides a streaming SHA-256 implementation. Nothing is
// published until the complete logical source has passed verification.
template<class Hash>
std::optional<PreparedModel> openModelRecord(Pack& pack,uint32_t raw,uint32_t packed,const Digest& id) {
    if (!pack.hasModelFile(raw,packed)) return {};
    auto residual=pack.read({ModelFile,raw,packed,0,id},32u<<20);
    if (residual.size()<36) return {};
    Digest source;
    uint32_t prefix;
    std::memcpy(source.data(),residual.data(),32);
    std::memcpy(&prefix,residual.data()+32,4);
    if (prefix<8 || prefix>residual.size()-36) return {};
    auto model=readModel(pack,source);
    if (!model) return {};
    PreparedModel result;
    result.materials=model->materialCount;
    result.surfaces=std::move(model->surfaces);
    const auto split=residual.begin()+36+prefix;
    result.prefix.assign(residual.begin()+36,split);
    result.tail.assign(split,residual.end());
    uint32_t cursor=prefix+4;
    result.streams.reserve(model->streams.size());
    for (auto& s:model->streams) {
        PreparedModel::StreamLayout stream{std::move(s),0};
        cursor+=stream.headerSize();
        stream.offset=cursor;
        cursor+=stream.size();
        result.streams.push_back(std::move(stream));
    }
    result.offset=cursor+4;
    result.tailOffset=result.offset+48*result.surfaces.size();
    if (result.size()!=raw) return {};
    Hash hash;
    if (!result.visit(0,raw,[&](const void* p,size_t n) { hash.update(p,n); }) ||
        hash.finish()!=source) return {};
    result.materialRows=modelMaterials(pack,result.prefix,prefix,result.materials);
    result.objects=modelObjects(pack,result.tail,0,result.surfaces.size());
    return result;
}

// Only the comparison reader needs the original stored bytes.
template<class Hash>
std::optional<PreparedModel> openModel(Pack& pack,uint32_t raw,const Bytes& packed) {
    if (packed.empty() || packed.size()>(32u<<20)) return {};
    return openModelRecord<Hash>(pack,raw,packed.size(),pack.fingerprint(packed.data(),packed.size()));
}

struct ModelLink {
    uint32_t raw,packed;
    Digest stored;
};
inline std::optional<ModelLink> findModelPath(Pack& pack,std::string path) {
    if (path.empty() || path.size()>1023 || path.find('\0')!=std::string::npos) return {};
    for (char& ch:path) {
        if (ch=='\\') ch='/';
        else if (ch>='A' && ch<='Z') ch+='a'-'A';
    }
    const auto id=pack.fingerprint(path.data(),path.size());
    const auto link=pack.read({ModelPath,0,0,0,id},40+1023);
    if (link.size()!=40+path.size() || std::memcmp(link.data()+40,path.data(),path.size())) return {};
    uint32_t raw,packed;
    Digest stored;
    std::memcpy(&raw,link.data(),4);
    std::memcpy(&packed,link.data()+4,4);
    std::memcpy(stored.data(),link.data()+8,32);
    if (!raw || !packed || raw>(32u<<20) || packed>(32u<<20)) return {};
    return ModelLink{raw,packed,stored};
}

template<class Hash>
std::optional<PreparedModel> openModelPath(Pack& pack,const std::string& path) {
    auto link=findModelPath(pack,path);
    if (!link) return {};
    return openModelRecord<Hash>(pack,link->raw,link->packed,link->stored);
}
}
