#pragma once
#include "vehicle_draws.h"

namespace fo2scene {
// Input order is the primary traversal, before per-bucket sorting. Tree
// and vehicle passes own disjoint slots and preserve their own order.
struct PrimaryQueues {
    struct Visit {
        enum Kind { Node, Surface } kind;
        uint32_t index;
    };
    struct Draw { uint32_t mesh,material,transform,key,flags; };
    using Limits=std::array<uint32_t,20>;
    std::array<std::vector<Draw>,20> buckets;
    uint32_t dropped=0;

    bool build(const CandidateView& view,const std::vector<Visit>& order,const Limits& limits,
               const TreePlan& trees,const VehicleDraws& vehicles) {
        for (auto& b:buckets) b.clear();
        dropped=0;
        size_t total=0;
        auto emit=[&](uint32_t slot,Draw draw) {
            if (slot>=buckets.size() || !draw.mesh || !draw.material) return false;
            if (buckets[slot].size()>=limits[slot]) { ++dropped; return true; }
            if (++total>65536) return false;
            buckets[slot].push_back(draw);
            return true;
        };
        for (auto visit:order) {
            if (visit.kind==Visit::Surface) {
                if (visit.index>=view.surfaces.size()) return false;
                const auto& s=view.surfaces[visit.index];
                if (s.tree || !emit(s.slot,{s.mesh,s.material,0,s.depthKey,0})) return false;
                continue;
            }
            if (visit.index>=view.nodes.size()) return false;
            const auto& node=view.nodes[visit.index];
            if (node.source==CandidateNode::Source::Driver) continue;
            uint32_t lod,key;
            float depth;
            if (!view.select(node,lod,depth)) return false;
            std::memcpy(&key,&depth,4);
            const auto& model=node.levels[lod];
            if (model.first>view.meshes.size() || model.count>view.meshes.size()-model.first) return false;
            for (uint32_t j=0;j<model.count;++j) {
                const auto& mesh=view.meshes[model.first+j];
                if (mesh.hidden && node.source==CandidateNode::Source::Regular) continue;
                if (!emit(mesh.bucket,{mesh.mesh,mesh.material,node.transform,key,node.flags})) return false;
            }
        }
        for (unsigned i=0;i<trees.buckets.size();++i)
            for (const auto& d:trees.buckets[i])
                if (!emit(trees.first+i,{d.mesh,d.material,d.transform,d.key,d.flags})) return false;
        for (const auto& d:vehicles.drivers)
            if (d.source>=view.nodes.size() || !emit(17,{d.mesh,d.material,view.nodes[d.source].transform,d.key,d.flags})) return false;
        for (const auto& d:vehicles.projections)
            if (!emit(4,{d.mesh,d.material,0,d.key,d.flags})) return false;
        return true;
    }
};
}
