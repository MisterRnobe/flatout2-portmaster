#pragma once
#include "command_queue.h"
#include "../scene/prepared_geometry.h"
#include "../render/geometry_schedule.h"

namespace fo2render::fifo {
// The consumer takes a single acquire snapshot of the published range.
// Entries stay in the ring until the entire window has completed.
// No waiting for a full window and no lookahead across an upload or sync.
class GeometryWindow {
public:
    static constexpr uint32_t capacity=GeometrySchedule::capacity;
private:
    std::array<fo2scene::PreparedGeometry,capacity> prepared;
    fo2scene::Visibility view;
    GeometrySchedule schedule;
public:
    static uint32_t span(const Cmd* ring,uint32_t mask,uint32_t tail,uint32_t published) {
        const auto available=published-tail;
        if (!available) return 0;
        const auto& first=ring[tail&mask];
        uint32_t n=0;
        while (n<available && n<capacity) {
            const auto& cmd=ring[(tail+n)&mask];
            if (cmd.op!=OpScene || cmd.detail!=MeshScene || cmd.context!=first.context ||
                cmd.rayOnly!=first.rayOnly) break;
            ++n;
        }
        return n;
    }

    template<class Packet,class Issue>
    void run(uint32_t n,bool cull,Packet&& packet,Issue&& issue) {
        schedule.run(n,[&](uint32_t i) {
            prepared[i].prepare(packet(i),view,cull);
        },[&](uint32_t i) {
            issue(i,prepared[i]);
        });
    }
};
}
