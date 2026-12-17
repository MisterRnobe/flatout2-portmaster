#pragma once
#include "frame_schedule.h"

namespace fo2render {
// Both cascades share the caster list and a single depth atlas. Publish the
// atlas to scene draws only after both preparation and encoding succeeded.
class ShadowGraph {
    FramePlan plan;
    FrameSchedule schedule;
    FramePlan::Id prepare,render;
    ShadowGraph() {
        using Kind=FramePlan::Kind;
        using Life=FramePlan::Lifetime;
        using Op=FramePlan::Operation;
        const auto casters=plan.resource(Kind::Buffer,Life::Transient);
        const auto atlas=plan.resource(Kind::Image,Life::Transient);
        prepare=plan.append({"shadow casters",Op::Upload,false,{},{},{casters}});
        render=plan.append({"sun",Op::Render,false,{casters},{},{atlas}});
        schedule=FrameSchedule::build(plan);
        schedule.verify(plan);
    }
public:
    template<class Prepare,class Render>
    static bool run(Prepare&& gather,Render&& encode) {
        static const ShadowGraph graph;
        for (const auto& wave:graph.schedule.waves)
            for (auto id:wave) {
                if (id==graph.prepare && !gather()) return false;
                if (id==graph.render && !encode()) return false;
            }
        return true;
    }
};
}
