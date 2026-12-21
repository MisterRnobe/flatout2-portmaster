#pragma once
#include "candidates.h"
#include <cstring>

namespace fo2scene {
// Rebuild the per-bucket sequence solely from the visible instance nodes.
// Draws reference the owning CandidateView for the transform and flags.
struct TrackInstances {
    struct Draw { uint32_t node,mesh,material,key; };
    std::array<std::vector<Draw>,20> buckets;
    std::array<uint32_t,3> levels{};
    uint32_t empty=0;

    bool build(const CandidateView& view) {
        for (auto& bucket:buckets) bucket.clear();
        levels={};
        empty=0;
        for (uint32_t i=0;i<view.nodes.size();++i) {
            const auto& node=view.nodes[i];
            if (node.source!=CandidateNode::Source::TrackInstance) continue;
            uint32_t lod,key;
            float depth;
            if (!view.select(node,lod,depth)) return false;
            std::memcpy(&key,&depth,sizeof key);
            ++levels[lod];
            const auto& model=node.levels[lod];
            if (model.first>view.meshes.size() || model.count>view.meshes.size()-model.first) return false;
            if (!model.count) ++empty;
            // This producer includes meshes suppressed by the regular node's hidden bit.
            for (unsigned j=0;j<model.count;++j) {
                const auto& mesh=view.meshes[model.first+j];
                if (mesh.bucket>=buckets.size()) return false;
                buckets[mesh.bucket].push_back({i,mesh.mesh,mesh.material,key});
            }
        }
        return true;
    }
};
}
