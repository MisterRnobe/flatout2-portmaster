#pragma once
#include "frame_schedule.h"

namespace fo2render {
// The scene snapshot and any material/water masks are produced before
// composition. The display backend owns the drawable and queue submission.
class PresentationGraph {
public:
    enum class Route { Base, Debug, Reflections };
    enum class Water { None, Surface, Replacement };
    enum class Step { Trace, Composite, Debug, Overlay, Capture, CubeFace, Present };
    enum Slot : FramePlan::Id { Base=1, Scene, Depth, Reflected, View, CubeHistory, CubeDepth, WaterNormals, WaterDepth, WaterColor, WaterLegacy };
private:
    FramePlan plan;
    FrameSchedule schedule;
    std::vector<Step> steps;
    PresentationGraph(Route route,bool capture,bool cube,Water water) {
        using Op=FramePlan::Operation;
        using Life=FramePlan::Lifetime;
        for (unsigned i=Base;i<=View;++i)
            plan.resource(FramePlan::Kind::Image,i<=Depth ? Life::Imported : Life::Transient);
        if (cube || water!=Water::None) {
            plan.resource(FramePlan::Kind::Image,Life::History);
            plan.resource(FramePlan::Kind::Image,Life::Transient);
        }
        if (water!=Water::None)
            for (unsigned i=WaterNormals;i<=unsigned(water==Water::Replacement ? WaterLegacy : WaterColor);++i)
                plan.resource(FramePlan::Kind::Image,Life::Imported);
        auto add=[&](Step step,FramePlan::Description desc) {
            plan.append(desc);
            steps.push_back(step);
        };
        if (route==Route::Reflections) {
            FramePlan::Description trace{"reflection trace",Op::Render,false,{Scene,Depth},{},{Reflected}};
            FramePlan::Description composite{"reflection composite",Op::Render,false,{Base,Scene,Depth,Reflected},{},{View}};
            if (water!=Water::None) {
                trace.samples.insert(trace.samples.end(),{WaterNormals,WaterDepth});
                composite.samples.insert(composite.samples.end(),{WaterNormals,WaterDepth,WaterColor});
                if (water==Water::Replacement) composite.samples.push_back(WaterLegacy);
            }
            add(Step::Trace,std::move(trace));
            add(Step::Composite,std::move(composite));
        } else if (route==Route::Debug) {
            add(Step::Debug,{"debug view",Op::Render,false,{Depth},{},{View}});
        }
        // A hidden overlay forwards the selected image unchanged.
        const auto image=route==Route::Base ? Base : View;
        add(Step::Overlay,{"overlay",Op::Render,false,{},{image},{image}});
        if (capture) add(Step::Capture,{"screenshot",Op::Readback,false,{image}});
        if (cube) {
            add(Step::CubeFace,{"cube-face",Op::Render,false,{},{},{CubeHistory,CubeDepth}});
        }
        add(Step::Present,{"display",Op::Present,false,{image}});
        schedule=FrameSchedule::build(plan);
        schedule.verify(plan);
    }
public:
    static const PresentationGraph& get(Route route,bool capture,bool cube=false,Water water=Water::None) {
        static const auto variants=[] {
            std::vector<PresentationGraph> result;
            for (auto r:{Route::Base,Route::Debug,Route::Reflections})
                for (bool screenshot:{false,true})
                    for (bool probe:{false,true})
                        for (auto layer:{Water::None,Water::Surface,Water::Replacement})
                            result.push_back(PresentationGraph(r,screenshot,probe,layer));
            return result;
        }();
        return variants[3*(4*unsigned(route)+2*unsigned(capture)+unsigned(cube))+unsigned(water)];
    }
    const FramePlan& description() const { return plan; }
    Step step(FramePlan::Id id) const { return steps.at(id); }
    template<class Execute> void run(Execute&& execute) const {
        for (const auto& wave:schedule.waves)
            for (auto id:wave) execute(steps[id],plan.passes()[id]);
    }
};
}
