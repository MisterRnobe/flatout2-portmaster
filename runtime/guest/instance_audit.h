#pragma once
#include "node_mirror.h"
#include "../scene/track_instances.h"
#include <cstdio>

namespace fo2guest {
// Replay 005A5300 from the primary visible list at 004CA1F3. This path
// uses an external transform and LOD table and emits every selected mesh.
struct InstanceAudit {
    fo2scene::TrackInstances plan;
    uint64_t views=0,instances=0,empty=0,invalid=0,predicted=0,matched=0;
    uint64_t slots[20]{},levels[3]{};

    template<class Read>
    bool gather(Read read,uint32_t context,NodeMirror& mirror) {
        auto& view=mirror.view;
        uint32_t range[2];
        float scale;
        if (!context || context>UINT32_MAX-0x1af || !read(context+0x1a8,range,8) ||
            !range[1] || range[0]<range[1] || (range[0]-range[1])%8 || (range[0]-range[1])/8>16384 ||
            !mirror.camera || mirror.camera>UINT32_MAX-0x11f || !read(mirror.camera+0x11c,&scale,4) ||
            !std::isfinite(scale) || (!view.nodes.empty() && scale!=view.scale)) return false;
        view.scale=scale;
        for (auto p=range[1];p<range[0];p+=8) {
            uint32_t node,type;
            if (!read(p,&node,4) || !node || !read(node,&type,4)) return false;
            if (type!=0x67d550) continue;
            uint32_t world,model;
            fo2scene::CandidateNode candidate;
            if (node>UINT32_MAX-31 || !read(node+0x14,&world,4) || !world || world>UINT32_MAX-63 ||
                !read(world,candidate.world.data(),64) || !read(node+12,&candidate.flags,4) ||
                !read(node+0x1c,&model,4) || !model || model>UINT32_MAX-47 ||
                !mirror.levels(read,model+16,candidate)) return false;
            for (float v:candidate.world) if (!std::isfinite(v)) return false;
            candidate.id=mirror.handle(node);
            candidate.source=fo2scene::CandidateNode::Source::TrackInstance;
            candidate.transform=mirror.handle(world);
            view.nodes.push_back(candidate);
        }
        return true;
    }

    template<class Read>
    void compare(Read read,uint32_t context,NodeMirror& mirror) {
        auto& view=mirror.view;
        auto nodes=view.nodes.size(),meshes=view.meshes.size();
        if (!view.complete || !gather(read,context,mirror) || !plan.build(view)) {
            ++invalid;
            view.nodes.resize(nodes);
            view.meshes.resize(meshes);
            return;
        }
        ++views;
        empty+=plan.empty;
        for (size_t i=0;i<plan.levels.size();++i) {
            levels[i]+=plan.levels[i];
            instances+=plan.levels[i];
        }
        for (size_t i=0;i<plan.buckets.size();++i) {
            auto& expected=plan.buckets[i];
            predicted+=expected.size();
            size_t cursor=0;
            for (auto& draw:view.buckets[i]) {
                if (cursor==expected.size()) break;
                if (draw.node!=UINT32_MAX) continue;
                auto& e=expected[cursor];
                auto& node=view.nodes[e.node];
                if (draw.mesh!=e.mesh || draw.material!=e.material || draw.transform!=node.transform ||
                    draw.depthKey!=e.key ||
                    draw.flags!=node.flags || draw.world!=node.world) continue;
                draw.node=e.node;
                ++matched;
                ++slots[i];
                ++cursor;
            }
        }
    }

    void report() const {
        std::fprintf(stderr,"[FO2 INSTANCES] views=%llu instances=%llu empty=%llu invalid=%llu predicted=%llu matched=%llu lod=%llu,%llu,%llu\n",
            views,instances,empty,invalid,predicted,matched,levels[0],levels[1],levels[2]);
        for (unsigned i=0;i<20;++i)
            if (slots[i]) std::fprintf(stderr,"[FO2 INSTANCE SLOT] slot=%u records=%llu\n",i,slots[i]);
    }
};
}
