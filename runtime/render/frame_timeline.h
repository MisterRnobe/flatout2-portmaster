#pragma once
#include "frame_schedule.h"

namespace fo2render {
// All edges point from an earlier declaration to a later one. Consequently
// a pass's earliest wave is final as soon as its inputs are known, even if
// the producer of the next segment has not run yet.
class FrameTimeline {
    using Id=FramePlan::Id;
    FrameSchedule schedule;
    std::vector<Id> levels;
    size_t edgeCursor=0;
    Id floor=0;
public:
    Id append(const FramePlan& plan) {
        const auto id=Id(levels.size());
        if (plan.passes().size()!=size_t(id)+1) throw std::logic_error("Skipped frame pass");
        const auto barrier=plan.passes().back().sideEffect;
        Id level=barrier ? Id(schedule.waves.size()) : floor;
        for (;edgeCursor<plan.edges().size();++edgeCursor) {
            const auto& edge=plan.edges()[edgeCursor];
            if (edge.destination!=id) throw std::logic_error("Unexpected frame edge");
            if (edge.source!=FramePlan::external)
                level=std::max(level,Id(levels.at(edge.source)+1));
        }
        if (barrier) floor=level+1;
        if (level==schedule.waves.size()) schedule.waves.emplace_back();
        schedule.waves[level].push_back(id);
        levels.push_back(level);
        return level;
    }
    Id wave(Id id) const { return levels.at(id); }
    const FrameSchedule& order() const { return schedule; }

    // Only the newly bound encoders can be dispatched. Project the whole
    // frame order onto them without visiting the already issued prefix.
    FrameSchedule pending(Id first,std::vector<Id> ids={}) const {
        if (first>levels.size()) throw std::out_of_range("Invalid dispatch boundary");
        for (Id i=first;i<levels.size();++i) ids.push_back(i);
        std::stable_sort(ids.begin(),ids.end(),[&](Id a,Id b){return levels[a]<levels[b];});
        FrameSchedule result;
        Id last=FramePlan::external;
        for (auto id:ids) {
            if (last!=levels[id]) result.waves.emplace_back();
            result.waves.back().push_back(id);
            last=levels[id];
        }
        return result;
    }
    void verify(const FramePlan& plan) const {
        schedule.verify(plan);
        if (FrameSchedule::build(plan).waves!=schedule.waves)
            throw std::logic_error("Whole frame order differs from dependency traversal");
    }
};
}
