#pragma once
#include "frame_schedule.h"

namespace fo2render {
// The scene snapshot and any material/water masks are produced before
// composition. The display backend owns the drawable and queue submission.
class PresentationGraph {
public:
    enum class Route { Base, Debug, Reflections };
    enum class Step { Trace, Composite, Debug, Overlay, Capture, Present };
    enum Slot : FramePlan::Id { Base=1, Scene, Depth, Reflected, View };
private:
    FramePlan plan;
    FrameSchedule schedule;
    std::vector<Step> steps;
    PresentationGraph(Route route,bool capture) {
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
        add(Step::Present,{"display",Op::Present,false,{image}});
        schedule=FrameSchedule::build(plan);
        schedule.verify(plan);
    }
public:
    static const PresentationGraph& get(Route route,bool capture) {
        static const PresentationGraph variants[]={
            {Route::Base,false},{Route::Base,true},{Route::Debug,false},{Route::Debug,true},
            {Route::Reflections,false},{Route::Reflections,true}};
        return variants[2*unsigned(route)+unsigned(capture)];
    }
    template<class Execute> void run(Execute&& execute) const {
        for (const auto& wave:schedule.waves)
            for (auto id:wave) execute(steps[id],plan.passes()[id]);
    }
};
}
