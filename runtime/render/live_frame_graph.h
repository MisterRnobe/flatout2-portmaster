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
    // A block can change owner only on a full overwrite in a later wave.
    // Check reads against the current owner even across sealed segments.
    struct Block { uintptr_t key; Id owner=0,wave=FramePlan::external; };
    std::vector<Block> blocks;
    std::vector<size_t> binding;
    size_t transfers=0;
    void acquire(const std::vector<Id>& wave) {
        if (blocks.empty()) return;
        auto access=[&](Id id,bool write) {
            if (id>=binding.size() || !binding[id]) return;
            auto& block=blocks[binding[id]-1];
            if (block.owner!=id) {
                if (!write || block.wave==issued.waves.size())
                    throw std::logic_error("Overlapping frame image lifetimes");
                if (block.owner) ++transfers;
                block.owner=id;
            }
            block.wave=Id(issued.waves.size());
        };
        for (auto index:wave) {
            const auto& pass=plan.passes()[index];
            for (auto read:pass.reads) access(read.version.resource,false);
            for (auto write:pass.writes) access(write.resource,true);
        }
    }
public:
    Id image(FramePlan::Lifetime life=FramePlan::Lifetime::Imported) {
        return plan.resource(FramePlan::Kind::Image,life);
    }
    Id buffer(FramePlan::Lifetime life=FramePlan::Lifetime::Imported) {
        return plan.resource(FramePlan::Kind::Buffer,life);
    }
    Id sharedImage(uintptr_t key) {
        if (!key) throw std::invalid_argument("Missing frame storage");
        size_t index=0;
        while (index<blocks.size() && blocks[index].key!=key) ++index;
        if (index==blocks.size()) blocks.push_back({key});
        auto id=image(FramePlan::Lifetime::Transient);
        binding.resize(id+1);
        binding[id]=index+1;
        return id;
    }
    size_t storageTransfers() const { return transfers; }
    const FramePlan& description() const { return plan; }
    void verify() const { issued.verify(plan); }

    void seal(const FramePlan::Description& pass) {
        std::vector<Id> wave{plan.append(pass)};
        acquire(wave);
        issued.waves.push_back(std::move(wave));
    }

    template<class Segment,class Bind,class Encode>
    void execute(const Segment& segment,Bind&& bind,Encode&& encode) {
        execute(segment,bind,encode,[](auto,auto&){});
    }

    // Dynamic replay streams are known only after geometry preparation.
    template<class Segment,class Bind,class Encode,class Inputs>
    void execute(const Segment& segment,Bind&& bind,Encode&& encode,Inputs&& inputs) {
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
            inputs(segment.step(index),desc.samples);
            desc.after=std::move(after[index++]);
            plan.append(desc);
        }
        auto schedule=FrameSchedule::build(plan,first);
        for (auto& wave:schedule.waves) {
            acquire(wave);
            for (auto id:wave) encode(segment.step(id-first),local.passes()[id-first]);
            issued.waves.push_back(std::move(wave));
        }
    }
};
}
