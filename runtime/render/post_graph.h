#pragma once
#include "frame_schedule.h"
#include <tuple>

namespace fo2render {
// Logical image slots survive resolution changes and history swaps. The
// compiled schedule owns no backend objects or frame-local constants.
class PostGraph {
public:
    enum class Route { Direct, Spatial, Temporal, Scale, Restore };
    enum class Step { Meter, Extract, BlurX, BlurY, Resolve, Edges, Weights, Blend, Temporal, Scale, Restore };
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
    PostGraph(bool meter,bool bloom,Route route,bool masks) {
        using Life=FramePlan::Lifetime;
        using Op=FramePlan::Operation;
        for (unsigned slot=1;slot<Count;++slot) {
            Life life=Life::Imported;
            switch (slot) {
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
        case Route::Direct: break;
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

    template<class Encode> void run(Encode&& encode) const {
        for (const auto& wave:schedule.waves)
            for (auto id:wave) encode(steps[id],plan.passes()[id]);
    }
};

class PostGraphCache {
    using Route=PostGraph::Route;
    std::map<std::tuple<bool,bool,Route,bool>,PostGraph> graphs;
public:
    const PostGraph& get(bool meter,bool bloom,Route route,bool masks) {
        return graphs.try_emplace(std::make_tuple(meter,bloom,route,masks),meter,bloom,route,masks).first->second;
    }
};
}
