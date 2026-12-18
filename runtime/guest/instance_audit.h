#pragma once
#include "node_mirror.h"
#include "../scene/track_instances.h"
#include <cstdio>

namespace fo2guest {
// Replay 005A5300 from the primary visible list at 004CA1F3. This path
// uses an external transform and LOD table and emits every selected mesh.
struct InstanceAudit {
    template<class Read>
    bool gather(Read read,uint32_t context,NodeMirror& mirror) {
        auto& view=mirror.view;
        if (!context || mirror.visibleContext!=context) return false;
        for (auto node:mirror.instanceNodes) {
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
};
}
