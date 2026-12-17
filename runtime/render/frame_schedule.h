#pragma once
#include "frame_plan.h"
#include <algorithm>

namespace fo2render {
// Each wave contains passes ready at the same time under the declared
// dependencies. A wave is not permission to run encoders concurrently.
struct FrameSchedule {
    using Id=FramePlan::Id;
    std::vector<std::vector<Id>> waves;

    // Earlier submissions have already finished encoding. Only dependencies
    // inside the newly available interval can restrict its waves.
    static FrameSchedule build(const FramePlan& plan,Id first=0) {
        const auto& passes=plan.passes();
        if (first>passes.size()) throw std::out_of_range("Invalid schedule boundary");
        const auto count=passes.size()-first;
        std::vector<std::vector<Id>> successors(count);
        std::vector<size_t> incoming(count);
        auto link=[&](Id from,Id to) {
            successors[from-first].push_back(to);
            ++incoming[to-first];
        };
        // Parallel edges (e.g. simultaneous RAW and WAW) each contribute
        // one incoming count and one release. Imports are already available.
        for (const auto& edge:plan.edges())
            if (edge.source!=FramePlan::external && edge.source>=first) link(edge.source,edge.destination);

        // A visible effect drains the preceding interval and gates the next.
        // Include consecutive effects even if neither touches a resource.
        Id start=first;
        for (Id i=first;i<passes.size();++i) {
            if (start>first) link(start-1,i);
            if (!passes[i].sideEffect) continue;
            for (Id j=start;j<i;++j) link(j,i);
            start=i+1;
        }

        FrameSchedule result;
        std::vector<Id> ready;
        for (Id i=0;i<incoming.size();++i)
            if (!incoming[i]) ready.push_back(first+i);
        size_t remaining=count;
        while (!ready.empty()) {
            std::sort(ready.begin(),ready.end());
            remaining-=ready.size();
            result.waves.emplace_back();
            result.waves.back().swap(ready);
            for (auto src:result.waves.back())
                for (auto dst:successors[src-first])
                    if (!--incoming[dst-first]) ready.push_back(dst);
        }
        if (remaining) throw std::logic_error("Cycle in frame schedule");
        return result;
    }

    // Replay the candidate against the versions consumed in recording order.
    // Verify the wave boundaries as well as the flattened execution order.
    void verify(const FramePlan& plan) const {
        const auto& passes=plan.passes();
        std::vector<Id> waveOf(passes.size(),FramePlan::external);
        std::vector<Id> version(plan.resources().size()+1);
        size_t position=0;
        for (Id w=0;w<waves.size();++w) {
            if (waves[w].empty()) throw std::logic_error("Empty frame wave");
            for (Id id:waves[w]) {
                if (id>=passes.size() || waveOf[id]!=FramePlan::external)
                    throw std::logic_error("Invalid or repeated scheduled pass");
                waveOf[id]=w;
                const auto& pass=passes[id];
                if (pass.sideEffect && (id!=position || waves[w].size()!=1))
                    throw std::logic_error("Displaced frame side effect");
                for (auto read:pass.reads)
                    if (version[read.version.resource]!=read.version.number)
                        throw std::logic_error("Scheduled read of wrong resource version");
                for (auto write:pass.writes)
                    if (++version[write.resource]!=write.number)
                        throw std::logic_error("Scheduled overwrite of wrong resource version");
                ++position;
            }
        }
        if (position!=passes.size()) throw std::logic_error("Missing scheduled pass");
        for (const auto& edge:plan.edges())
            if (edge.source!=FramePlan::external && waveOf[edge.source]>=waveOf[edge.destination])
                throw std::logic_error("Unordered frame dependency");
        Id latest=0;
        for (Id i=0;i<passes.size();++i) {
            if (waveOf[i]<latest) throw std::logic_error("Pass crossed a frame side effect");
            if (passes[i].sideEffect) latest=waveOf[i]+1;
        }
    }
};
}
