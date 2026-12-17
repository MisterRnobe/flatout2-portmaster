#pragma once
#include "node_mirror.h"
#include "../scene/vehicle_draws.h"
#include <cstdio>

namespace fo2guest {
struct VehicleAudit {
    fo2scene::VehicleDraws plan;
    uint64_t views=0,invalid=0,sources=0,empty[2]{},bones=0;
    struct Counts { uint64_t predicted=0,actual=0,matched=0; } projections,drivers;

    template<class Read>
    bool gather(Read read,NodeMirror& mirror) {
        auto& view=mirror.view;
        // 004CA343 submits the registered projectors after the visible list.
        uint32_t range[2];
        if (!view.complete || !read(0x8dc890,range,8) || range[1]<range[0] ||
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

    template<class Read>
    void compare(Read read,NodeMirror& mirror) {
        ++views;
        if (!gather(read,mirror)) { ++invalid; return; }
        auto& view=mirror.view;
        sources+=view.projections.size();
        for (unsigned j=0;j<2;++j) empty[j]+=plan.empty[j];
        for (auto slot:{4,17}) {
            auto& counts=slot==4 ? projections : drivers;
            auto& expected=slot==4 ? plan.projections : plan.drivers;
            auto& actual=view.buckets[slot];
            counts.predicted+=expected.size();
            counts.actual+=actual.size();
            for (size_t j=0;j<expected.size() && j<actual.size();++j) {
                auto& a=actual[j];
                const auto& e=expected[j];
                if (a.mesh!=e.mesh || a.material!=e.material || a.depthKey!=e.key || a.flags!=e.flags) continue;
                if (slot==4) {
                    if (a.transform || a.node!=UINT32_MAX) continue;
                    a.projection=e.source;
                } else {
                    const auto& node=view.nodes[e.source];
                    if (a.node!=e.source || a.transform!=node.transform || a.boneCount!=node.boneCount ||
                        std::memcmp(&view.bones[node.firstBone],&view.bones[a.firstBone],64*a.boneCount)) continue;
                    bones+=a.boneCount;
                }
                ++counts.matched;
            }
        }
    }

    void report() const {
        std::fprintf(stderr,"[FO2 VEHICLES] views=%llu invalid=%llu sources=%llu emptyA=%llu emptyB=%llu "
            "projections=%llu actual4=%llu matched4=%llu drivers=%llu actual17=%llu matched17=%llu bones=%llu\n",
            views,invalid,sources,empty[0],empty[1],projections.predicted,projections.actual,projections.matched,
            drivers.predicted,drivers.actual,drivers.matched,bones);
    }
};
}
