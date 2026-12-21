#pragma once
#include "frame_timeline.h"
#include <functional>
#include <optional>

namespace fo2render {
// The timeline spans the complete frame. Issued records the physical
// encoder order, which can retain extra boundaries for borrowed handles.
class LiveFrameGraph {
    using Id=FramePlan::Id;
    FramePlan plan;
    FrameTimeline timeline;
    FrameSchedule issued;
    struct Block {
        uintptr_t key;
        Id owner=0;
        std::vector<Id> users;
    };
    std::vector<Block> blocks;
    std::vector<size_t> binding;
    size_t transfers=0;
    struct Upload { Id pass; std::function<void()> run; };
    std::vector<Upload> uploads;
    size_t completed=0,streams=0,singles=0,segments=0;
    std::optional<FramePlan::Description> stream;
    bool executing=false,presentation=false;
    struct Scope {
        LiveFrameGraph& graph;
        Scope(LiveFrameGraph& g,bool present):graph(g) {
            if (g.executing) throw std::logic_error("Nested frame dispatch");
            g.executing=true;
            g.presentation=present;
        }
        ~Scope() { graph.executing=graph.presentation=false; }
    };

    // Distinct image handles can occupy the same Metal heap range. The
    // next owner must follow every outstanding reader, even if that reader
    // appeared earlier in the stream than another, shorter dependency chain.
    Id record(FramePlan::Description desc,Id first) {
        auto index=Id(plan.passes().size());
        Id minimum=0;
        auto touch=[&](Id id,bool write) {
            if (id>=binding.size() || !binding[id]) return;
            auto& block=blocks[binding[id]-1];
            if (block.owner!=id) {
                if (!write) throw std::logic_error("Stale frame image");
                if (block.owner) {
                    for (auto user:block.users) {
                        if (user==index) throw std::logic_error("Simultaneous frame aliases");
                        // Within one segment the original layout must already
                        // separate owners. Cross-segment reuse adds real edges.
                        if (user<first) desc.after.push_back(user);
                        else minimum=std::max(minimum,Id(timeline.wave(user)+1));
                    }
                    ++transfers;
                }
                block.owner=id;
                block.users.clear();
            }
            if (block.users.empty() || block.users.back()!=index) block.users.push_back(index);
        };
        if (!blocks.empty()) {
            for (auto id:desc.samples) touch(id,false);
            for (auto id:desc.loads) touch(id,false);
            for (auto id:desc.writes) touch(id,true);
        }
        auto id=plan.append(desc);
        if (timeline.append(plan)<minimum)
            throw std::logic_error("Overlapping frame image lifetimes");
        return id;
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
    const FrameSchedule& schedule() const { return timeline.order(); }
    const FrameSchedule& encoded() const { return issued; }
    size_t completedUploads() const { return completed; }
    bool inPresentation() const { return presentation; }
    size_t streamedPasses() const { return streams; }
    size_t directPasses() const { return singles; }
    size_t segmentPasses() const { return segments; }
    void verify() const {
        if (stream || executing) throw std::logic_error("Unfinished frame encoder");
        if (streams+singles+segments+completed!=plan.passes().size())
            throw std::logic_error("Unissued frame pass");
        if (!uploads.empty()) throw std::logic_error("Unfinished frame uploads");
        timeline.verify(plan);
        issued.verify(plan);
    }

    // Only immutable, independently owned payloads can survive a call
    // boundary. A fresh texture is invisible to the GPU until submission.
    void deferTexture(Id target,std::function<void()> upload) {
        if (executing || (stream && std::find(stream->writes.begin(),stream->writes.end(),target)!=stream->writes.end()) ||
            !upload || !target || target>plan.resources().size() || plan.written(target) ||
            plan.resources()[target-1].kind!=FramePlan::Kind::Image ||
            plan.resources()[target-1].lifetime!=FramePlan::Lifetime::Transient ||
            (target<binding.size() && binding[target]))
            throw std::invalid_argument("Invalid deferred texture");
        auto id=Id(plan.passes().size());
        record({"texture-upload",FramePlan::Operation::Upload,false,{},{},{target}},id);
        uploads.push_back({id,std::move(upload)});
    }
private:
    template<class Encode>
    void dispatch(Id first,Encode&& encode,bool drain=true) {
        auto jobs=drain ? std::exchange(uploads,{}) : std::vector<Upload>{};
        std::vector<Id> pending;
        for (auto& job:jobs) pending.push_back(job.pass);
        auto work=timeline.pending(first,std::move(pending));
        for (auto& wave:work.waves) {
            for (auto id:wave) {
                if (id>=first) {
                    encode(id-first);
                } else {
                    auto job=std::lower_bound(jobs.begin(),jobs.end(),id,
                        [](const Upload& job,Id index){return job.pass<index;});
                    job->run();
                    ++completed;
                }
            }
            issued.waves.push_back(std::move(wave));
        }
    }
public:
    void flushUploads() {
        if (!uploads.empty()) dispatch(Id(plan.passes().size()),[](Id){});
    }

private:
    template<class Encode>
    void issueOne(FramePlan::Description pass,Encode&& encode) {
        Scope scope(*this,false);
        const auto start=plan.edges().size();
        const auto id=record(std::move(pass),Id(plan.passes().size()));
        bool drain=false;
        // Unrelated immutable uploads can cross encoder boundaries. Drain
        // before any consumer, overwrite, explicit dependency or CPU fence.
        if (!uploads.empty()) {
            drain=plan.passes()[id].sideEffect;
            for (size_t i=start;!drain && i<plan.edges().size();++i) {
                auto src=plan.edges()[i].source;
                if (src==FramePlan::external || src<uploads.front().pass) continue;
                auto it=std::lower_bound(uploads.begin(),uploads.end(),src,
                    [](const Upload& job,Id index){return job.pass<index;});
                drain=it!=uploads.end() && it->pass==src;
            }
        }
        dispatch(id,[&](Id){encode();},drain);
    }
public:
    // Only host writes to new storage can be published during a render stream.
    template<class Encode>
    void issue(FramePlan::Description pass,Encode&& encode) {
        if (stream) {
            if (pass.operation!=FramePlan::Operation::Upload || pass.sideEffect ||
                !pass.samples.empty() || !pass.loads.empty() || pass.writes.empty())
                throw std::logic_error("Frame command inside an open render encoder");
            for (auto id:pass.writes)
                if (!id || id>plan.resources().size() || plan.written(id) ||
                    plan.resources()[id-1].lifetime!=FramePlan::Lifetime::Transient ||
                    (id<binding.size() && binding[id]) ||
                    std::find(stream->writes.begin(),stream->writes.end(),id)!=stream->writes.end())
                    throw std::logic_error("Upload overlaps an active render pass");
        }
        issueOne(std::move(pass),std::forward<Encode>(encode));
        ++singles;
    }

    // Attachments are fixed at open. Material inputs are discovered as the
    // renderer binds them. A failed encoder allocation publishes no writes.
    template<class Open>
    bool beginRender(FramePlan::Description pass,Open&& open) {
        if (executing || stream || pass.operation!=FramePlan::Operation::Render || pass.writes.empty())
            throw std::logic_error("Invalid render encoder scope");
        for (auto id:pass.writes)
            if (!id || id>plan.resources().size() || plan.resources()[id-1].kind!=FramePlan::Kind::Image)
                throw std::logic_error("Invalid render attachment");
        for (auto id:pass.loads) {
            if (std::find(pass.writes.begin(),pass.writes.end(),id)==pass.writes.end() ||
                (plan.resources()[id-1].lifetime==FramePlan::Lifetime::Transient && !plan.written(id)) ||
                (id<binding.size() && binding[id] && blocks[binding[id]-1].owner!=id))
                throw std::logic_error("Invalid render attachment load");
        }
        Scope scope(*this,false);
        if (!open()) return false;
        stream=std::move(pass);
        return true;
    }
    std::vector<Id>& renderInputs() { return stream.value().samples; }
    template<class Close>
    void endRender(Close&& close) {
        if (!stream || executing) throw std::logic_error("No open render encoder");
        auto pass=std::move(*stream);
        stream.reset();
        issueOne(std::move(pass),std::forward<Close>(close));
        ++streams;
    }

    template<class Segment,class Bind,class Encode>
    void execute(const Segment& segment,Bind&& bind,Encode&& encode) {
        execute(segment,bind,encode,[](auto,auto&){});
    }

    // Dynamic replay streams are known only after geometry preparation.
    template<class Segment,class Bind,class Encode,class Inputs>
    void execute(const Segment& segment,Bind&& bind,Encode&& encode,Inputs&& inputs) {
        if (stream || executing) throw std::logic_error("Frame segment inside an open encoder");
        const auto& local=segment.description();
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
        // A lazy binding can publish a texture upload. Freeze the segment
        // indices only after all resource producers have entered the plan.
        std::vector<FramePlan::Description> descriptions;
        descriptions.reserve(local.passes().size());
        for (const auto& pass:local.passes()) {
            FramePlan::Description desc{pass.name,pass.operation,pass.sideEffect};
            for (auto read:pass.reads) {
                auto id=resolve(read.version.resource);
                if (read.sampled) desc.samples.push_back(id);
                if (read.loaded) desc.loads.push_back(id);
            }
            for (auto write:pass.writes) desc.writes.push_back(resolve(write.resource));
            inputs(segment.step(Id(descriptions.size())),desc.samples);
            descriptions.push_back(std::move(desc));
        }
        const auto first=Id(plan.passes().size());
        for (auto edge:local.edges())
            if (edge.hazard==FramePlan::Hazard::Order)
                descriptions[edge.destination].after.push_back(first+edge.source);
        for (auto& desc:descriptions) record(std::move(desc),first);
        Scope scope(*this,!local.passes().empty() && local.passes().back().operation==FramePlan::Operation::Present);
        dispatch(first,[&](Id index){encode(segment.step(index),local.passes()[index]);});
        segments+=local.passes().size();
    }
};
}
