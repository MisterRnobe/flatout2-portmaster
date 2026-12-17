#pragma once
#include "frame_schedule.h"

namespace fo2render {
// The scene snapshot and any material/water masks are produced before
// composition. The display backend owns the drawable and queue submission.
class PresentationGraph {
public:
    enum class Route { Base, Debug, Reflections };
    enum class Step { Trace, Composite, Debug, Overlay, Capture, CubeFace, Present };
    enum Slot : FramePlan::Id { Base=1, Scene, Depth, Reflected, View, CubeHistory, CubeDepth };
private:
    FramePlan plan;
    FrameSchedule schedule;
    std::vector<Step> steps;
    PresentationGraph(Route route,bool capture,bool cube) {
        using Op=FramePlan::Operation;
        using Life=FramePlan::Lifetime;
        for (unsigned i=Base;i<=View;++i)
            plan.resource(FramePlan::Kind::Image,i<=Depth ? Life::Imported : Life::Transient);
        auto add=[&](Step step,FramePlan::Description desc) {
            plan.append(desc);
            steps.push_back(step);
        };
        if (route==Route::Reflections) {
            add(Step::Trace,{"reflection trace",Op::Render,false,{Scene,Depth},{},{Reflected}});
            add(Step::Composite,{"reflection composite",Op::Render,false,{Base,Scene,Depth,Reflected},{},{View}});
        } else if (route==Route::Debug) {
            add(Step::Debug,{"debug view",Op::Render,false,{Depth},{},{View}});
        }
        // A hidden overlay forwards the selected image unchanged.
        const auto image=route==Route::Base ? Base : View;
        add(Step::Overlay,{"overlay",Op::Render,false,{},{image},{image}});
        if (capture) add(Step::Capture,{"screenshot",Op::Readback,false,{image}});
        if (cube) {
            plan.resource(FramePlan::Kind::Image,Life::History);
            plan.resource(FramePlan::Kind::Image,Life::Transient);
            add(Step::CubeFace,{"cube-face",Op::Render,false,{},{},{CubeHistory,CubeDepth}});
        }
        add(Step::Present,{"display",Op::Present,false,{image}});
        schedule=FrameSchedule::build(plan);
        schedule.verify(plan);
    }
public:
    static const PresentationGraph& get(Route route,bool capture,bool cube=false) {
        static const auto variants=[] {
            std::vector<PresentationGraph> result;
            for (auto r:{Route::Base,Route::Debug,Route::Reflections})
                for (bool screenshot:{false,true})
                    for (bool probe:{false,true})
                        result.push_back(PresentationGraph(r,screenshot,probe));
            return result;
        }();
        return variants[4*unsigned(route)+2*unsigned(capture)+unsigned(cube)];
    }
    const FramePlan& description() const { return plan; }
    Step step(FramePlan::Id id) const { return steps.at(id); }
    template<class Execute> void run(Execute&& execute) const {
        for (const auto& wave:schedule.waves)
            for (auto id:wave) execute(steps[id],plan.passes()[id]);
    }
};
}
