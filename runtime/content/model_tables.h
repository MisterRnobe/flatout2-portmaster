#pragma once
#include "model_file.h"

namespace fo2content {
// Only the FAC1 decoder uses the original byte layout. These owning rows
// survive destruction of the verified prefix, stream headers and tail.
struct MaterialRow {
    std::array<std::string,4> names;
    std::array<uint8_t,92> parameters;
};
struct NodeRow {
    std::string name;
    std::array<uint8_t,64> transform{};
    std::array<float,10> bounds{};
    std::vector<uint32_t> refs;
};
struct ModelTables {
    std::vector<MaterialRow> materials;
    std::vector<Stream> streams;
    std::vector<Surface> surfaces;
    std::array<std::vector<NodeRow>,3> objects;

    uint32_t sectionSize(unsigned section) const {
        return section ? objects.at(section-1).size() : surfaces.size();
    }
};

// FMD1 contains little-endian values and length-delimited byte strings.
// No guest pointers, padding, original file offsets or stream headers.
namespace detail {
struct TableReader {
    const Bytes& data;
    size_t pos=0;
    bool copy(void* dest,size_t size) {
        if (size>data.size()-pos) return false;
        if (size) std::memcpy(dest,data.data()+pos,size);
        pos+=size;
        return true;
    }
    bool word(uint32_t& value) { return copy(&value,4); }
    bool name(std::string& dest,uint32_t length) {
        if (length>=0x4000 || length>data.size()-pos ||
            std::memchr(data.data()+pos,0,length)) return false;
        dest.assign(reinterpret_cast<const char*>(data.data()+pos),length);
        pos+=length;
        return true;
    }
};
}

inline std::optional<ModelTables> readModelTables(Pack& pack,const ModelLink& link) {
    const auto data=pack.read({NativeTables,link.raw,link.packed,0,link.stored},32u<<20);
    if (data.size()<40 || std::memcmp(data.data(),"FMD1",4)) return {};
    detail::TableReader reader{data,4};
    Digest source;
    uint32_t materials;
    if (!reader.copy(source.data(),source.size()) || !reader.word(materials) ||
        !materials || materials>512) return {};
    auto mesh=readModel(pack,source);
    if (!mesh || mesh->materialCount!=materials) return {};
    ModelTables result;
    result.streams=std::move(mesh->streams);
    result.surfaces=std::move(mesh->surfaces);
    result.materials.resize(materials);
    for (auto& row:result.materials) {
        uint32_t lengths[4];
        if (!reader.copy(lengths,sizeof lengths) ||
            !reader.copy(row.parameters.data(),row.parameters.size())) return {};
        for (unsigned i=0;i<4;++i)
            if (!reader.name(row.names[i],lengths[i])) return {};
    }
    for (unsigned kind=0;kind<3;++kind) {
        uint32_t count;
        if (!reader.word(count) || count>4096 || (!kind && !count)) return {};
        auto& table=result.objects[kind];
        table.resize(count);
        for (auto& row:table) {
            if (kind) {
                uint32_t length;
                if (!reader.word(length) || !reader.name(row.name,length) ||
                    !reader.copy(row.transform.data(),row.transform.size())) return {};
            } else {
                if (!reader.copy(row.bounds.data(),40)) return {};
                for (float v:row.bounds) if (!std::isfinite(v)) return {};
            }
            if (kind==2) continue;
            uint32_t refs;
            const auto limit=kind ? result.objects[0].size() : result.surfaces.size();
            if (!reader.word(refs) || refs>(kind ? 3 : limit)) return {};
            row.refs.resize(refs);
            if (!reader.copy(row.refs.data(),refs*4)) return {};
            for (auto id:row.refs) if (id>=limit) return {};
        }
    }
    if (reader.pos!=data.size()) return {};
    return result;
}
}
