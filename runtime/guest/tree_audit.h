#pragma once
#include "node_mirror.h"
#include <cstdio>

namespace fo2guest {
struct TreeAudit {
    fo2scene::TreePlan plan;
    template<class Read>
    bool gather(Read read,uint32_t context,uint16_t control,NodeMirror& mirror) {
        auto& input=mirror.view.foliage;
        input.trees.clear();
        float limits[4][2];
        if (!context || mirror.visibleContext!=context || !read(0x69ba70,limits,sizeof limits)) return false;
        for (unsigned i=0;i<2;++i)
            input.bands[i]={limits[0][i],limits[1][i],limits[2][i],limits[3][i]};
        input.rounding=fo2scene::TreeLod::Rounding((control>>10)&3);
        auto part=[&](uint32_t address,fo2scene::TreeSource::Part& out) {
            if (!address) return true;
            uint32_t material;
            if (!read(address,&material,4)) return false;
            out={mirror.handle(address),mirror.handle(material)};
            return true;
        };
        for (auto node:mirror.treeNodes) {
            uint32_t distant,meshes[3];
            fo2scene::TreeSource tree;
            if (node>UINT32_MAX-0x67 || !read(node+8,&tree.category,4) || !read(node+12,&distant,4) ||
                !read(node+16,tree.world.data(),64) || !read(node+0x5c,meshes,12) ||
                !part(meshes[0],tree.trunk) || !part(meshes[1],tree.leaves) ||
                !part(meshes[2],tree.detail) || !part(distant,tree.distant)) return false;
            for (float v:tree.world) if (!std::isfinite(v)) return false;
            tree.id=mirror.handle(node);
            input.trees.push_back(tree);
        }
        return true;
    }
};
}
