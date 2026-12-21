#pragma once
#include "frame_plan.h"
#include <optional>
#include <set>

namespace fo2render {
// Fixed passes are complete at declaration. Streamed passes know their
// attachments up front, but acquire inputs as draw packets arrive.
class PassDeclarations {
    using Id=FramePlan::Id;
    using Set=std::set<Id>;
    FramePlan graph;
    std::optional<FramePlan::Description> pending;
    Set inputs,outputs;
public:
    Id image(FramePlan::Lifetime lifetime) {
        return graph.resource(FramePlan::Kind::Image,lifetime);
    }
    Id buffer(FramePlan::Lifetime life) {
        return graph.resource(FramePlan::Kind::Buffer,life);
    }
    // CPU copies made while recording are prerequisites of the pending
    // consumer. Group them into one logical producer, never a GPU encoder.
    void upload(const Set& writes) {
        if (!pending) throw std::logic_error("Upload without a consumer");
        FramePlan::Description copy;
        copy.operation=FramePlan::Operation::Upload;
        copy.name="cpu-upload";
        copy.writes.assign(writes.begin(),writes.end());
        graph.append(copy);
    }
    void begin(FramePlan::Description pass,bool streaming=false) {
        seal();
        if (streaming) pending=std::move(pass);
        else graph.append(pass);
    }
    void input(Id id) {
        if (!pending) throw std::logic_error("Undeclared streaming input");
        inputs.insert(id);
    }
    void output(Id id) {
        if (!pending) throw std::logic_error("Undeclared streaming output");
        outputs.insert(id);
    }
    void cancelStream() {
        pending.reset();
        inputs.clear();
        outputs.clear();
    }
    const FramePlan& seal() {
        if (pending) {
            pending->samples.insert(pending->samples.end(),inputs.begin(),inputs.end());
            pending->writes.insert(pending->writes.end(),outputs.begin(),outputs.end());
            graph.append(*pending);
            cancelStream();
        }
        return graph;
    }

    // Check access modes separately. Dependency edges alone cannot
    // distinguish sampling an image from loading the same attachment.
    static bool matches(const FramePlan::Pass& pass,const std::string& name,
                        FramePlan::Operation op,const Set& samples,const Set& loads,const Set& writes) {
        if (pass.name!=name || pass.operation!=op || pass.writes.size()!=writes.size()) return false;
        size_t sampled=0,loaded=0;
        for (auto read:pass.reads) {
            if (read.sampled) sampled+=samples.count(read.version.resource);
            if (read.loaded) loaded+=loads.count(read.version.resource);
            if (read.sampled!=bool(samples.count(read.version.resource)) ||
                read.loaded!=bool(loads.count(read.version.resource))) return false;
        }
        for (auto write:pass.writes) if (!writes.count(write.resource)) return false;
        return sampled==samples.size() && loaded==loads.size();
    }
};
}
