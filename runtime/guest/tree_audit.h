#pragma once
#include "node_mirror.h"
#include <cstdio>

namespace fo2guest {
struct TreeAudit {
    fo2scene::TreePlan plan;
    uint64_t views=0,invalid=0,nearOnly=0,blended=0,farOnly=0,rejected=0;
    struct Counts { uint64_t predicted=0,actual=0,matched=0; };
    std::array<Counts,7> counts{};

    // 005538E0 uses a category-specific threshold table shared by the view.
    template<class Read>
    bool gather(Read read,uint32_t context,uint16_t control,NodeMirror& mirror) {
        auto& input=mirror.view.foliage;
        input.trees.clear();
        float limits[4][2];
        if (!mirror.visible(read,context) || !read(0x69ba70,limits,sizeof limits)) return false;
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
    template<class Read>
    void compare(Read read,uint32_t context,uint16_t control,NodeMirror& mirror) {
        auto& view=mirror.view;
        if (!view.complete || !gather(read,context,control,mirror) ||
            !plan.build(view.foliage,view.camera,view.scale)) {
            ++invalid;
            view.foliage.trees.clear();
            return;
        }
        ++views;
        nearOnly+=plan.nearOnly;
        farOnly+=plan.farOnly;
        blended+=plan.blended;
        rejected+=plan.rejected;
        for (unsigned i=0;i<counts.size();++i) {
            auto& observed=view.buckets[plan.first+i];
            auto& expected=plan.buckets[i];
            auto& c=counts[i];
            c.predicted+=expected.size();
            c.actual+=observed.size();
            for (size_t j=0;j<expected.size() && j<observed.size();++j) {
                auto& draw=observed[j];
                auto& e=expected[j];
                if (draw.node!=UINT32_MAX || draw.mesh!=e.mesh || draw.material!=e.material ||
                    draw.transform!=e.transform || draw.depthKey!=e.key || draw.flags!=e.flags) continue;
                if (e.transform && draw.world!=view.foliage.trees[e.tree].world) continue;
                draw.tree=e.tree;
                ++c.matched;
            }
        }
    }
    void report() const {
        std::fprintf(stderr,"[FO2 TREE LOD] views=%llu invalid=%llu near=%llu blended=%llu far=%llu rejected=%llu\n",
                     views,invalid,nearOnly,blended,farOnly,rejected);
        for (unsigned i=0;i<counts.size();++i) {
            auto& c=counts[i];
            std::fprintf(stderr,"[FO2 TREE SLOT] slot=%u predicted=%llu actual=%llu matched=%llu\n",
                         plan.first+i,c.predicted,c.actual,c.matched);
        }
    }
};
}
