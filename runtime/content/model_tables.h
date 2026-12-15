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

// Input is the verified result of openModelPath. The comparison reader
// permits missing optional indices, production requires all used tables.
inline std::optional<ModelTables> takeModelTables(PreparedModel&& source) {
    if (source.materialRows.empty() || source.materialRows.size()!=source.materials ||
        source.materials>512 || source.objects[0].empty() ||
        source.streams.empty() || source.surfaces.empty()) return {};
    ModelTables result;
    result.materials.reserve(source.materials);
    for (const auto& row:source.materialRows) {
        MaterialRow material;
        material.parameters=row.parameters;
        for (unsigned i=0;i<4;++i)
            material.names[i].assign(reinterpret_cast<const char*>(source.prefix.data()+row.offsets[i]),
                                     row.lengths[i]);
        result.materials.push_back(std::move(material));
    }
    result.streams.reserve(source.streams.size());
    for (auto& stream:source.streams) result.streams.push_back(std::move(stream));
    result.surfaces=std::move(source.surfaces);
    for (unsigned k=0;k<3;++k) {
        auto& table=result.objects[k];
        table.reserve(source.objects[k].size());
        for (auto& row:source.objects[k]) {
            NodeRow node;
            node.bounds=row.bounds;
            node.refs=std::move(row.refs);
            if (k) {
                node.name.assign(reinterpret_cast<const char*>(source.tail.data()+row.name),row.length);
                std::memcpy(node.transform.data(),source.tail.data()+row.data+(k==1 ? 8 : 4),64);
            }
            table.push_back(std::move(node));
        }
    }
    return result;
}
}
