#pragma once
#include "node_mirror.h"
#include "../scene/vehicle_draws.h"
#include <cstdio>

namespace fo2guest {
struct VehicleAudit {
    fo2scene::VehicleDraws plan;
    template<class Read>
    bool gather(Read read,NodeMirror& mirror) {
        auto& view=mirror.view;
        // 004CA343 submits the registered projectors after the visible list.
        uint32_t range[2];
        if (!read(0x8dc890,range,8) || range[1]<range[0] ||
            (range[1]-range[0])%4 || (range[1]-range[0])/4>16384 || (!range[0] && range[1])) return false;
        for (auto p=range[0];p<range[1];p+=4) {
            uint32_t node,type;
            if (!read(p,&node,4) || !node || !read(node,&type,4) || type!=0x673ba4) return false;
            fo2scene::ProjectionNode candidate;
            if (node>UINT32_MAX-0x8d || !read(node+16,candidate.box.lo,12) ||
                !read(node+28,candidate.box.hi,12)) return false;
            candidate.flags=0x3f;
            for (unsigned j=0;j<2;++j) {
                auto mesh=node+0x40+j*0x34;
                auto& part=candidate.parts[j];
                uint32_t material;
                if (!read(mesh,&material,4) || !read(mesh+24,&part.vertices,2)) return false;
                part.mesh=mirror.handle(mesh);
                part.material=mirror.handle(material);
            }
            view.projections.push_back(candidate);
        }
        NodeMirror::Slots slots;
        if (!read(mirror.queues,slots.data(),sizeof slots)) return false;
        for (auto i:{4,17})
            if (slots[i].limit<slots[i].begin || (slots[i].limit-slots[i].begin)%16) return false;
        return plan.build(view,(slots[4].limit-slots[4].begin)/16,(slots[17].limit-slots[17].begin)/16);
    }
};
}
