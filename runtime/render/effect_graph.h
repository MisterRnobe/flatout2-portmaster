#pragma once
#include "frame_schedule.h"
#include <array>

namespace fo2render {
// ObjectGraph orders successive color versions. Each effect resolves its
// vertex stream and program within that draw, before any subsequent upload.
class EffectGraph {
public:
    enum class Kind { Transparent, Sprite, Water, Screen, Frontend };
    enum class Depth { Off, Test, Write };
    enum class Step { PrepareSprite, Geometry, Program, Raster };
    enum Slot : FramePlan::Id { Color=1, Z, Source, Material, SpriteStream, BoundGeometry, Program, WaveA, WaveB, BottomCube, SkyCube };
private:
    FramePlan plan;
    FrameSchedule schedule;
    std::vector<Step> steps;
    EffectGraph(Kind kind,Depth depth) {
        using K=FramePlan::Kind;
        using L=FramePlan::Lifetime;
        using O=FramePlan::Operation;
        for (unsigned i=Color;i<=Program;++i)
            plan.resource(i<=Z ? K::Image : K::Buffer,i<=Material ? L::Imported : L::Transient);
        auto add=[&](Step step,FramePlan::Description desc) {
            plan.append(desc);
            steps.push_back(step);
        };
        bool sprite=kind==Kind::Sprite;
        if (sprite) add(Step::PrepareSprite,{"sprite stream",O::Compute,false,{Source,Material},{},{SpriteStream}});
        add(Step::Geometry,{"effect geometry",O::Compute,false,{sprite ? SpriteStream : Source},{},{BoundGeometry}});
        FramePlan::Description program{"effect program",O::Compute,false,{Material},{},{Program}};
        // Frontend geometry validation also selects the menu or garage program.
        if (kind==Kind::Frontend) program.samples.push_back(BoundGeometry);
        add(Step::Program,std::move(program));
        FramePlan::Description raster{kind==Kind::Screen ? "screen" : kind==Kind::Frontend ? "frontend" :
                                      kind==Kind::Water ? "water" : sprite ? "sprite" : "transparent",
                                      O::Render,false,{BoundGeometry,Program},{Color},{Color}};
        if (kind==Kind::Water) {
            for (unsigned i=WaveA;i<=SkyCube;++i)
                raster.samples.push_back(plan.resource(K::Image,L::Imported));
        }
        if (depth!=Depth::Off) raster.loads.push_back(Z);
        if (depth==Depth::Write) raster.writes.push_back(Z);
        add(Step::Raster,std::move(raster));
        schedule=FrameSchedule::build(plan);
        schedule.verify(plan);
    }
public:
    static const EffectGraph& get(Kind kind,Depth depth) {
        static const auto variants=[] {
            std::vector<EffectGraph> graphs;
            for (auto k:{Kind::Transparent,Kind::Sprite,Kind::Water,Kind::Screen,Kind::Frontend})
                for (auto z:{Depth::Off,Depth::Test,Depth::Write}) graphs.push_back(EffectGraph(k,z));
            return graphs;
        }();
        return variants.at(3*unsigned(kind)+unsigned(depth));
    }
    template<class Execute> bool run(Execute&& execute) const {
        for (const auto& wave:schedule.waves)
            for (auto id:wave)
                if (!execute(steps[id],plan.passes()[id])) return false;
        return true;
    }
};

// Resolve the scene before the first eligible HUD draw. Depth selection can
// discard a candidate, in which case the backend skips its color snapshot.
class HudBoundaryGraph {
public:
    enum class Step { CopyScene, Atmosphere, SelectDepth, Snapshot };
    enum Slot : FramePlan::Id { Color=1, Depth, Scratch, SelectedDepth, Scene };
private:
    FramePlan plan;
    FrameSchedule schedule;
    std::vector<Step> steps;
    HudBoundaryGraph(bool atmosphere,bool capture) {
        using L=FramePlan::Lifetime;
        using O=FramePlan::Operation;
        for (unsigned i=Color;i<=Scene;++i)
            plan.resource(FramePlan::Kind::Image,i<=Depth ? L::Imported : L::Transient);
        auto add=[&](Step step,FramePlan::Description desc) {
            plan.append(desc);
            steps.push_back(step);
        };
        if (atmosphere) {
            add(Step::CopyScene,{"atmosphere-copy",O::Copy,false,{Color},{},{Scratch}});
            add(Step::Atmosphere,{"atmosphere",O::Render,false,{Scratch,Depth},{},{Color}});
        }
        if (capture) {
            add(Step::SelectDepth,{"select scene",O::Copy,false,{Color,Depth},{},{SelectedDepth}});
            add(Step::Snapshot,{"pre-hud",O::Copy,false,{Color},{},{Scene},{FramePlan::Id(steps.size()-1)}});
        }
        schedule=FrameSchedule::build(plan);
        schedule.verify(plan);
    }
public:
    static const HudBoundaryGraph& get(bool atmosphere,bool capture) {
        static const HudBoundaryGraph variants[]={{false,false},{false,true},{true,false},{true,true}};
        return variants[2*unsigned(atmosphere)+unsigned(capture)];
    }
    template<class Execute> void run(Execute&& execute) const {
        for (const auto& wave:schedule.waves)
            for (auto id:wave) execute(steps[id],plan.passes()[id]);
    }
};

// One layer can collect multiple water surfaces. Seed private depth once,
// accumulate normals and preserve the scene color at each replay boundary.
class WaterCaptureGraph {
public:
    enum class Step { Clear, CopyDepth, Surface, CopyColor };
    enum Slot : FramePlan::Id { Scene=1, Depth, Normals, WaterDepth, Snapshot, Legacy, WaveA, WaveB };
private:
    FramePlan plan;
    FrameSchedule schedule;
    std::vector<Step> steps;
    WaterCaptureGraph(bool fresh,bool legacy,bool pool) {
        using L=FramePlan::Lifetime;
        using O=FramePlan::Operation;
        for (unsigned i=Scene;i<=Legacy;++i)
            plan.resource(FramePlan::Kind::Image,fresh && i>=Normals ? L::Transient : L::Imported);
        auto add=[&](Step step,FramePlan::Description desc) {
            plan.append(desc);
            steps.push_back(step);
        };
        std::vector<FramePlan::Id> colors{Normals};
        if (legacy) colors.push_back(Legacy);
        if (fresh) {
            add(Step::Clear,{"water targets",O::Render,false,{},{},colors});
            add(Step::CopyDepth,{"water-z",O::Copy,false,{Depth},{},{WaterDepth},{0}});
        }
        colors.push_back(WaterDepth);
        FramePlan::Description surface{"water normals",O::Render,false,{},colors,colors};
        // Only the pool normal shader reads the two scrolling maps.
        // Physics-backed wet surfaces use their own material variants.
        if (pool) for (unsigned i=WaveA;i<=WaveB;++i)
            surface.samples.push_back(plan.resource(FramePlan::Kind::Image,L::Imported));
        add(Step::Surface,std::move(surface));
        add(Step::CopyColor,{"water-color",O::Copy,false,{Scene},{},{Snapshot},{FramePlan::Id(steps.size()-1)}});
        schedule=FrameSchedule::build(plan);
        schedule.verify(plan);
    }
public:
    static const WaterCaptureGraph& get(bool fresh,bool legacy,bool pool) {
        static const auto variants=[] {
            std::vector<WaterCaptureGraph> graphs;
            for (bool f:{false,true}) for (bool l:{false,true}) for (bool p:{false,true})
                graphs.push_back(WaterCaptureGraph(f,l,p));
            return graphs;
        }();
        return variants[4*unsigned(fresh)+2*unsigned(legacy)+unsigned(pool)];
    }
    template<class Execute> void run(Execute&& execute) const {
        for (const auto& wave:schedule.waves)
            for (auto id:wave) execute(steps[id],plan.passes()[id]);
    }
};
}
