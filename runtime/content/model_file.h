#pragma once
#include "model.h"
#include "model_materials.h"
#include "model_objects.h"

namespace fo2content {
struct SurfaceTable {
    uint32_t offset=0,materials=0;
    struct StreamLayout {
        uint32_t count,stride,layout,type,offset;
        uint32_t headerSize() const { return type==Vertices ? 20 : 12; }
        uint32_t size() const { return count*stride; }
    };
    std::vector<StreamLayout> streams;
    std::vector<Surface> surfaces;
    std::vector<ModelMaterial> materialRows;
    ObjectTables objects;
};

// Rebuild the exact byte view still consumed by the game's CPU model loader.
// The compressed source selects the recipe. Check the complete result before
// returning even one block, so a failed match can use the original inflater.
inline Bytes modelFile(Pack& pack,uint32_t raw,const Bytes& packed,SurfaceTable* table=nullptr) {
    if (packed.size()>(32u<<20) || !pack.hasModelFile(raw,packed.size())) return {};
    auto residual=pack.read({ModelFile,raw,uint32_t(packed.size()),0,
                             pack.fingerprint(packed.data(),packed.size())},32u<<20);
    if (residual.size()<36) return {};
    Digest source;
    uint32_t prefix;
    std::memcpy(source.data(),residual.data(),32);
    std::memcpy(&prefix,residual.data()+32,4);
    if (prefix<8 || prefix>residual.size()-36) return {};
    auto model=readModel(pack,source);
    if (!model) return {};
    size_t size=residual.size()-36+8+48*model->surfaces.size();
    for (const auto& stream:model->streams)
        size+=stream.bytes.size()+(stream.type==Vertices ? 20 : 12);
    if (size!=raw) return {};
    Bytes out;
    out.reserve(raw);
    auto word=[&](uint32_t value) {
        auto p=reinterpret_cast<const uint8_t*>(&value);
        out.insert(out.end(),p,p+4);
    };
    auto split=residual.begin()+36+prefix;
    out.insert(out.end(),residual.begin()+36,split);
    word(model->streams.size());
    SurfaceTable result;
    for (const auto& stream:model->streams) {
        word(stream.type==Vertices ? 1 : 2);
        word(0);
        word(stream.count);
        if (stream.type==Vertices) { word(stream.stride); word(stream.layout); }
        // Keep offsets into the verified file view, without retaining a
        // second copy of the FAC1 payloads or pointers into a moving vector.
        if (table) result.streams.push_back({stream.count,stream.stride,stream.layout,
                                             stream.type,uint32_t(out.size())});
        out.insert(out.end(),stream.bytes.begin(),stream.bytes.end());
    }
    word(model->surfaces.size());
    const auto offset=uint32_t(out.size());
    for (const auto& s:model->surfaces) {
        const auto& v=model->streams[s.vertexStream];
        word(0); word(s.material); word(s.vertexCount); word(v.layout);
        word(s.strip ? s.indexCount-2 : s.indexCount/3);
        word(s.strip ? 5 : 4); word(s.indexCount); word(2);
        word(s.vertexStream); word(s.firstVertex*v.stride);
        word(s.indexStream); word(s.firstIndex*2);
    }
    const auto tail=uint32_t(out.size());
    out.insert(out.end(),split,residual.end());
    if (pack.fingerprint(out.data(),out.size())!=source) return {};
    if (table) {
        result.offset=offset;
        result.materials=model->materialCount;
        result.materialRows=modelMaterials(pack,out,prefix,model->materialCount);
        result.objects=modelObjects(pack,out,tail,model->surfaces.size());
        result.surfaces=std::move(model->surfaces);
        *table=std::move(result);
    }
    return out;
}
}
