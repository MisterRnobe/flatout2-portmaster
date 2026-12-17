#pragma once
#include "track_selection.h"
#include "tree_lod.h"
#include <cmath>

namespace fo2scene {
// All handles are local to one view generation. Zero denotes a missing asset.
struct CandidateMesh {
    uint32_t mesh, material, bucket;
    bool hidden;
    Bounds local{};
    bool bounded=false;
};
struct CandidateModel {
    uint32_t model=0, first=0, count=0;
    float threshold=0;
};
struct CandidateNode {
    enum class Source { Regular, TrackInstance, Driver };
    Source source=Source::Regular;
    uint32_t id=0, transform=0, flags=0, count=0, forced=UINT32_MAX;
    Matrix world=identity;
    uint32_t firstBone=0, boneCount=0;
    std::array<CandidateModel,3> levels{};
};
struct ProjectionNode {
    struct Part { uint32_t mesh=0,material=0; uint16_t vertices=0; };
    Bounds box{};
    uint32_t flags=0;
    Part parts[2];
};
// Source node is an index into nodes. A preselected draw has no known
// alternatives. Skinned draws index the view's palette instead of a matrix.
struct CandidateDraw {
    uint32_t node=UINT32_MAX, mesh=0, material=0, depthKey=0, flags=0;
    uint32_t surface=UINT32_MAX, tree=UINT32_MAX, projection=UINT32_MAX, transform=0;
    Matrix world=identity;
    uint32_t firstBone=0, boneCount=0;
};
struct CandidateView {
    uint64_t generation=0;
    Matrix camera=identity;
    float scale=1;
    std::vector<CandidateNode> nodes;
    std::vector<CandidateMesh> meshes;
    std::array<std::vector<CandidateDraw>,20> buckets;
    std::vector<Matrix> bones;
    std::vector<TrackSurface> surfaces;
    std::vector<ProjectionNode> projections;
    TreeLod foliage;
    bool complete=false;
    void reset() {
        complete=false;
        for (auto& bucket:buckets) bucket.clear();
        bones.clear();
        surfaces.clear();
        projections.clear();
        foliage.trees.clear();
        ++generation;
        camera=identity;
        scale=1;
        nodes.clear();
        meshes.clear();
    }
    // Preserve the lifted order of operations and round at the original float stores.
    bool select(const CandidateNode& node,uint32_t& level,float& depth) const {
        if (!node.count || node.count>node.levels.size()) return false;
        const double x=double(node.world[12])-camera[12],y=double(node.world[13])-camera[13],
                     z=double(node.world[14])-camera[14];
        depth=float((z*camera[10]+y*camera[9])+x*camera[8]);
        const float distance=float(std::sqrt((z*z+y*y)+x*x)*scale);
        if (!std::isfinite(depth) || !std::isfinite(distance)) return false;
        if (node.forced!=UINT32_MAX) level=node.forced;
        else {
            level=0;
            while (level+1<node.count && distance>node.levels[level+1].threshold) ++level;
        }
        return level<node.count;
    }
};
}
