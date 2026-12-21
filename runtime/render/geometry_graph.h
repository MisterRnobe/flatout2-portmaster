#pragma once
#include "frame_schedule.h"
#include <array>
#include <optional>

namespace fo2render {
// A submission describes logical contents. A backend can keep several
// submissions in one physical pass, including ordered alpha draws.
class GeometryGraph {
public:
    enum class Sun { Off, Reuse, Refresh };
    enum class Step { Shadows, Prepare, Raster };
    enum Slot : FramePlan::Id { Color=1, Depth, Material, Vehicle, Atlas, Probe, Mesh };
    struct Layout {
        Sun sun;
        bool water,masks,probe;
        unsigned index() const {
            return unsigned(sun)*8 + 4*unsigned(water) + 2*unsigned(masks) + unsigned(probe);
        }
    };
    enum class Transition { Continue, Resume, Restart };
    // A changed set of attachments can split an encoder without resolving
    // the HDR layer. Depth stays logically live while water samples it.
    template<class Image> struct Targets {
        Image color,depth,material,vehicle;
        bool stencil,sampleDepth;
        Transition transition(const Targets& next,bool clear,bool unified) const {
            if (clear || color!=next.color || depth!=next.depth) return Transition::Restart;
            if (material==next.material && vehicle==next.vehicle &&
                stencil==next.stencil && sampleDepth==next.sampleDepth) return Transition::Continue;
            return unified ? Transition::Resume : Transition::Restart;
        }
    };
private:
    FramePlan plan;
    FrameSchedule schedule;
    std::vector<Step> steps;
public:
    explicit GeometryGraph(Layout layout) {
        using Life=FramePlan::Lifetime;
        using Kind=FramePlan::Kind;
        using Op=FramePlan::Operation;
        for (unsigned slot=Color;slot<Mesh;++slot)
            plan.resource(Kind::Image,slot==Atlas && layout.sun==Sun::Refresh ? Life::Transient :
                                      slot==Probe ? Life::History : Life::Imported);
        plan.resource(Kind::Buffer,Life::Transient);
        auto add=[&](Step step,FramePlan::Description desc) {
            plan.append(desc);
            steps.push_back(step);
        };
        // Finish a shadow refresh before retaining streamed geometry. A
        // failed refresh retries the submission with direct lighting.
        if (layout.sun==Sun::Refresh)
            add(Step::Shadows,{"shadow atlas",Op::Render,true,{},{},{Atlas}});
        add(Step::Prepare,{"scene geometry",Op::Upload,false,{},{},{Mesh}});
        FramePlan::Description raster{"scene raster",Op::Render,false,{Mesh},{Color},{Color}};
        if (layout.sun!=Sun::Off) raster.samples.push_back(Atlas);
        if (layout.probe) raster.samples.push_back(Probe);
        if (layout.water) raster.samples.push_back(Depth);
        else {
            raster.loads.push_back(Depth);
            raster.writes.push_back(Depth);
        }
        if (layout.masks) {
            raster.loads.insert(raster.loads.end(),{Material,Vehicle});
            raster.writes.insert(raster.writes.end(),{Material,Vehicle});
        }
        add(Step::Raster,std::move(raster));
        schedule=FrameSchedule::build(plan);
        schedule.verify(plan);
    }
    template<class Execute> bool run(Execute&& execute) const {
        for (const auto& wave:schedule.waves)
            for (auto id:wave)
                if (!execute(steps[id],plan.passes()[id])) return false;
        return true;
    }
};

class GeometryGraphCache {
    std::array<std::optional<GeometryGraph>,24> graphs;
public:
    const GeometryGraph& get(GeometryGraph::Layout layout) {
        auto& graph=graphs[layout.index()];
        if (!graph) graph.emplace(layout);
        return *graph;
    }
};
}
