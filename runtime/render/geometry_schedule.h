#pragma once
#include "frame_schedule.h"
#include <array>

namespace fo2render {
// Each packet owns one private visibility list. Raster operations consume
// successive versions of the same target, preserving blend and depth order.
// The compiled steps hold indices only, never pointers into the FIFO.
class GeometrySchedule {
public:
    static constexpr uint32_t capacity=32;
private:
    struct Step { uint32_t index; bool prepare; };
    std::array<std::vector<Step>,capacity> cache;

    static std::vector<Step> compile(uint32_t count) {
        using Kind=FramePlan::Kind;
        using Life=FramePlan::Lifetime;
        using Op=FramePlan::Operation;
        FramePlan plan;
        auto target=plan.resource(Kind::Image,Life::Imported);
        std::vector<Step> steps,ordered;
        for (uint32_t i=0;i<count;++i) {
            auto visible=plan.resource(Kind::Buffer,Life::Transient);
            plan.append({"visibility",Op::Compute,false,{},{},{visible}});
            steps.push_back({i,true});
            plan.append({"geometry",Op::Render,false,{visible},{target},{target}});
            steps.push_back({i,false});
        }
        auto schedule=FrameSchedule::build(plan);
        schedule.verify(plan);
        for (auto& wave:schedule.waves)
            for (auto id:wave) ordered.push_back(steps[id]);
        return ordered;
    }
public:
    template<class Prepare,class Draw>
    void run(uint32_t count,Prepare&& prepare,Draw&& draw) {
        if (!count || count>capacity) throw std::invalid_argument("Invalid geometry window");
        auto& steps=cache[count-1];
        if (steps.empty()) steps=compile(count);
        for (auto step:steps) {
            if (step.prepare) prepare(step.index);
            else draw(step.index);
        }
    }
};
}
