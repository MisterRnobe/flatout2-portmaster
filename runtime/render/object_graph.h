#pragma once
#include "frame_schedule.h"
#include <array>

namespace fo2render {
// Each packet inherits one pass. Resolve independent objects together while
// the geometry revision is stable. A new upload seals the preceding segment.
class ObjectGraph {
public:
    static constexpr unsigned capacity=16;
    struct Stats {
        unsigned groups=0,singles=0,objects=0,uploads=0,prepared=0,issued=0,applied=0,published=0;
        unsigned segments=0,batched=0;
    };
private:
    enum class Op { Upload, Resolve, Draw, Publish };
    struct Step { Op op; unsigned index=0; };
    using Steps=std::vector<Step>;
    std::array<Steps,4*(capacity+1)> cache;

    static Steps compile(unsigned count,bool upload,bool publish) {
        using Kind=FramePlan::Kind;
        using Life=FramePlan::Lifetime;
        using Action=FramePlan::Operation;
        FramePlan plan;
        auto geometry=plan.resource(Kind::Buffer,upload ? Life::Transient : Life::Imported);
        auto state=plan.resource(Kind::Buffer,Life::Imported);
        auto target=plan.resource(Kind::Image,Life::Imported);
        Steps steps,ordered;
        if (upload) {
            plan.append({"group uploads",Action::Upload,true,{},{},{geometry}});
            steps.push_back({Op::Upload});
        }
        for (unsigned i=0;i<count;++i) {
            auto object=plan.resource(Kind::Buffer,Life::Transient);
            plan.append({"material inputs",Action::Compute,false,{state,geometry},{},{object}});
            steps.push_back({Op::Resolve,i});
            // Successive target versions preserve depth, blending and side
            // effects of the original draw order, including rejected draws.
            plan.append({"material draw",Action::Render,false,{object,geometry},{target},{target}});
            steps.push_back({Op::Draw,i});
        }
        if (publish) {
            // Publication must follow the last draw, even if the scheduler
            // can otherwise run it alongside the first draw.
            plan.append({"group state",Action::Compute,true,{state,geometry,target},{},{state}});
            steps.push_back({Op::Publish});
        }
        auto schedule=FrameSchedule::build(plan);
        schedule.verify(plan);
        for (const auto& wave:schedule.waves)
            for (auto id:wave) ordered.push_back(steps[id]);
        return ordered;
    }
public:
    // Only the compiled indices survive this call. The caller owns all
    // resources, including scratch slots [0,capacity) for resolved inputs.
    template<class Packet,class Upload,class Resolve,class Draw,class Publish>
    void run(const Packet& packet,Upload&& upload,Resolve&& resolve,Draw&& draw,Publish&& publish,Stats* stats=nullptr) {
        const auto& items=packet.objects;
        if (stats) {
            if (packet.publishState) ++stats->groups;
            else ++stats->singles;
            stats->uploads+=packet.uploads.size();
        }
        unsigned cursor=0;
        size_t first=0;
        while (first<items.size()) {
            const unsigned end=items[first].endUpload;
            if (end<cursor || end>packet.uploads.size()) throw std::logic_error("Invalid object upload boundary");
            std::array<size_t,capacity> indices;
            unsigned n=0;
            while (first<items.size() && items[first].endUpload==end && n<capacity) {
                if (items[first].range.triangles) indices[n++]=first;
                ++first;
            }
            const bool commit=packet.publishState && first==items.size();
            const bool writes=cursor!=end;
            auto& steps=cache[n*4+2*unsigned(writes)+unsigned(commit)];
            if (steps.empty()) steps=compile(n,writes,commit);
            if (stats) {
                ++stats->segments;
                stats->objects+=n;
                if (n>1) stats->batched+=n;
            }
            for (auto step:steps) {
                switch (step.op) {
                case Op::Upload:
                    while (cursor<end) {
                        upload(packet.uploads[cursor++]);
                        if (stats) ++stats->applied;
                    }
                    break;
                case Op::Resolve:
                    resolve(step.index,items[indices[step.index]]);
                    if (stats) ++stats->prepared;
                    break;
                case Op::Draw:
                    draw(step.index,items[indices[step.index]]);
                    if (stats) ++stats->issued;
                    break;
                case Op::Publish:
                    publish(items.back());
                    if (stats) ++stats->published;
                    break;
                }
            }
        }
        if (cursor!=packet.uploads.size()) throw std::logic_error("Unconsumed group uploads");
    }
};
}
