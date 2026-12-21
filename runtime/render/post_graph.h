#pragma once
#include "transient_images.h"
#include <tuple>

namespace fo2render {
// Logical image slots survive resolution changes and history swaps. The
// compiled schedule owns no backend objects or frame-local constants.
class PostGraph {
public:
    enum class Velocity { None, Camera, Objects };
    enum class Route { MotionOnly, Preview, Direct, Spatial, Temporal, Scale, Restore };
    enum class Step { CameraMotion, ObjectMotion, Preview, Meter, Extract, BlurX, BlurY, Resolve, Edges, Weights, Blend, Temporal, Scale, Restore };
    enum Slot : FramePlan::Id {
        Scene=1, Depth, Output, Motion, ExposureIn, ExposureOut, Highlights,
        Scratch, Resolved, EdgeMap, WeightMap, HistoryIn, HistoryOut,
        Scaled, FullDepth, Material, Vehicle, FullMaterial, FullVehicle, Count
    };
private:
    FramePlan plan;
    FrameSchedule schedule;
    std::vector<Step> steps;
public:
    PostGraph(bool meter,bool bloom,Route route,bool masks,Velocity velocity=Velocity::None) {
        using Life=FramePlan::Lifetime;
        using Op=FramePlan::Operation;
        for (unsigned slot=1;slot<Count;++slot) {
            Life life=Life::Imported;
            switch (slot) {
            case Motion:
                if (velocity!=Velocity::None) life=Life::Transient;
                break;
            case ExposureIn: case ExposureOut: case HistoryIn: case HistoryOut:
                life=Life::History; break;
            case Highlights: case Scratch: case Resolved: case EdgeMap: case WeightMap: case Scaled:
                life=Life::Transient; break;
            }
            plan.resource(FramePlan::Kind::Image,life);
        }
        auto add=[&](Step step,FramePlan::Description desc) {
            plan.append(desc);
            steps.push_back(step);
        };
        if (velocity!=Velocity::None)
            add(Step::CameraMotion,{"camera-motion",Op::Render,false,{Depth},{},{Motion}});
        if (velocity==Velocity::Objects)
            add(Step::ObjectMotion,{"object-motion",Op::Render,false,{},{Motion,Depth},{Motion,Depth}});
        if (route==Route::MotionOnly || route==Route::Preview) {
            if (route==Route::Preview)
                add(Step::Preview,{"Motion vector preview",Op::Render,false,{Motion},{},{Output}});
            schedule=FrameSchedule::build(plan);
            schedule.verify(plan);
            return;
        }
        if (meter) add(Step::Meter,{"HDR exposure",Op::Render,false,{Scene,ExposureIn},{},{ExposureOut}});
        if (bloom) {
            add(Step::Extract,{"HDR highlights",Op::Render,false,{Scene},{},{Highlights}});
            add(Step::BlurX,{"HDR bloom X",Op::Render,false,{Highlights},{},{Scratch}});
            add(Step::BlurY,{"HDR bloom Y",Op::Render,false,{Scratch},{},{Highlights}});
        }
        FramePlan::Description resolve{"resolve",Op::Render,false,{Scene,Depth}};
        if (meter) resolve.samples.push_back(ExposureOut);
        if (bloom) resolve.samples.push_back(Highlights);
        if (route==Route::Direct) resolve.loads.push_back(Output);
        resolve.writes.push_back(route==Route::Direct ? Output : Resolved);
        add(Step::Resolve,std::move(resolve));
        switch (route) {
        case Route::MotionOnly: case Route::Preview: case Route::Direct: break;
        case Route::Spatial:
            add(Step::Edges,{"SMAA edge detection",Op::Render,false,{Resolved},{},{EdgeMap}});
            add(Step::Weights,{"SMAA area weights",Op::Render,false,{EdgeMap},{},{WeightMap}});
            add(Step::Blend,{"SMAA neighbourhood blend",Op::Render,false,{Resolved,WeightMap},{},{Output}});
            break;
        case Route::Temporal:
            add(Step::Temporal,{"taa",Op::Render,false,{Resolved,HistoryIn,Motion,Depth},{},{Output,HistoryOut}});
            break;
        case Route::Scale:
            add(Step::Scale,{"fx-scale",Op::Compute,true,{Resolved,Depth,Motion},{},{Scaled}});
            [[fallthrough]];
        case Route::Restore: {
            FramePlan::Description restore{"fx-restore",Op::Render,false,
                {route==Route::Scale ? Scaled : Resolved,Depth},{},{Output,FullDepth}};
            if (masks) {
                restore.samples.insert(restore.samples.end(),{Material,Vehicle});
                restore.writes.insert(restore.writes.end(),{FullMaterial,FullVehicle});
            }
            add(Step::Restore,std::move(restore));
            break;
        }
        }
        schedule=FrameSchedule::build(plan);
        schedule.verify(plan);
    }

    const FramePlan& description() const { return plan; }
    TransientImages transientImages() const { return {plan,schedule}; }
    Step step(FramePlan::Id id) const { return steps.at(id); }
    template<class Encode> void run(Encode&& encode) const {
        for (const auto& wave:schedule.waves)
            for (auto id:wave) encode(steps[id],plan.passes()[id]);
    }
};

class PostGraphCache {
    using Route=PostGraph::Route;
    using Velocity=PostGraph::Velocity;
    std::map<std::tuple<bool,bool,Route,bool,Velocity>,PostGraph> graphs;
public:
    const PostGraph& get(bool meter,bool bloom,Route route,bool masks,Velocity velocity=Velocity::None) {
        return graphs.try_emplace(std::make_tuple(meter,bloom,route,masks,velocity),meter,bloom,route,masks,velocity).first->second;
    }
};
}
