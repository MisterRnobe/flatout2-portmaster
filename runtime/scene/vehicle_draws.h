#pragma once
#include "candidates.h"

namespace fo2scene {
struct VehicleDraws {
    struct Draw {
        uint32_t source,mesh,material,key,flags;
    };
    std::vector<Draw> projections,drivers;
    uint32_t empty[2]{};

    bool build(const CandidateView& view,size_t projectionLimit,size_t driverLimit) {
        projections.clear();
        drivers.clear();
        empty[0]=empty[1]=0;
        const auto& camera=view.camera;
        for (uint32_t i=0;i<view.projections.size();++i) {
            const auto& node=view.projections[i];
            const auto& b=node.box;
            // Keep the intermediate float stores of 004C1DF0.
            float x=float(float((double(b.hi[0])+b.lo[0])*0.5)-camera[12]);
            float y=float((double(b.hi[1])+b.lo[1])*0.5-camera[13]);
            double z=double(float(double(b.hi[2])+b.lo[2]))*0.5-camera[14];
            double d=(z*camera[10]+double(y)*camera[9])+double(x)*camera[8];
            float depth=d<0 ? 0.f : float(d);
            if (!std::isfinite(d) || !std::isfinite(depth)) return false;
            uint32_t key;
            std::memcpy(&key,&depth,4);
            for (unsigned j=0;j<2;++j) {
                const auto& part=node.parts[j];
                if (!part.vertices) { ++empty[j]; continue; }
                if (!part.mesh || !part.material) return false;
                if (projections.size()<projectionLimit)
                    projections.push_back({i,part.mesh,part.material,key,node.flags<<8});
            }
        }
        for (uint32_t i=0;i<view.nodes.size();++i) {
            const auto& node=view.nodes[i];
            if (node.source!=CandidateNode::Source::Driver) continue;
            uint32_t lod,key;
            float depth;
            if (!view.select(node,lod,depth)) return false;
            const auto& model=node.levels[lod];
            if (!model.count) continue;
            if (model.first>view.meshes.size() || model.count>view.meshes.size()-model.first ||
                !node.boneCount || node.firstBone>view.bones.size() ||
                node.boneCount>view.bones.size()-node.firstBone) return false;
            std::memcpy(&key,&depth,4);
            // Skinned models submit the whole level regardless of the regular mesh flags.
            for (uint32_t j=0;j<model.count && drivers.size()<driverLimit;++j) {
                const auto& mesh=view.meshes[model.first+j];
                drivers.push_back({i,mesh.mesh,mesh.material,key,node.flags});
            }
        }
        return true;
    }
};
}
