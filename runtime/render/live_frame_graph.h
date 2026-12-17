#pragma once
#include "frame_schedule.h"

namespace fo2render {
// Encoder scopes arrive incrementally. A sealed scope is immutable, while
// a newly available group can be scheduled as a whole. Backend callbacks
// and borrowed handles never outlive execute().
class LiveFrameGraph {
    using Id=FramePlan::Id;
    FramePlan plan;
    FrameSchedule issued;
public:
    Id image(FramePlan::Lifetime life=FramePlan::Lifetime::Imported) {
        return plan.resource(FramePlan::Kind::Image,life);
    }
    const FramePlan& description() const { return plan; }
    void verify() const { issued.verify(plan); }

    void seal(const FramePlan::Description& pass) {
        issued.waves.push_back({plan.append(pass)});
    }

    template<class Segment,class Bind,class Encode>
    void execute(const Segment& segment,Bind&& bind,Encode&& encode) {
        const auto& local=segment.description();
        const auto first=Id(plan.passes().size());
        std::vector<Id> slots(local.resources().size()+1);
        auto resolve=[&](Id slot) {
            if (!slots.at(slot)) {
                const auto& resource=local.resources().at(slot-1);
                auto id=bind(slot,resource);
                if (!id) {
                    if (resource.lifetime!=FramePlan::Lifetime::Transient)
                        throw std::logic_error("Unbound frame input");
                    id=plan.resource(resource.kind,resource.lifetime);
                }
                if (plan.resources().at(id-1).kind!=resource.kind)
                    throw std::logic_error("Frame resource kind mismatch");
                slots[slot]=id;
            }
            return slots[slot];
        };
        std::vector<std::vector<Id>> after(local.passes().size());
        for (auto edge:local.edges())
            if (edge.hazard==FramePlan::Hazard::Order)
                after[edge.destination].push_back(first+edge.source);
        Id index=0;
        for (auto& pass:local.passes()) {
            FramePlan::Description desc{pass.name,pass.operation,pass.sideEffect};
            for (auto read:pass.reads) {
                auto id=resolve(read.version.resource);
                if (read.sampled) desc.samples.push_back(id);
                if (read.loaded) desc.loads.push_back(id);
            }
            for (auto write:pass.writes) desc.writes.push_back(resolve(write.resource));
            desc.after=std::move(after[index++]);
            plan.append(desc);
        }
        auto schedule=FrameSchedule::build(plan,first);
        for (auto& wave:schedule.waves) {
            for (auto id:wave) encode(segment.step(id-first),local.passes()[id-first]);
            issued.waves.push_back(std::move(wave));
        }
    }
};
}
