#pragma once
#include "frame_schedule.h"
#include <algorithm>
#include <cstddef>

namespace fo2render {
// Wave intervals are inclusive. A resource retains its storage across all
// versions, including any gaps between a write and a later attachment load.
class TransientImages {
    using Id=FramePlan::Id;
    struct Span {
        Id first=FramePlan::external,last=0;
        bool overlaps(Span b) const { return first<=b.last && b.first<=last; }
    };
    std::vector<Span> spans;
public:
    TransientImages(const FramePlan& plan,const FrameSchedule& schedule)
        : spans(plan.resources().size()+1) {
        schedule.verify(plan);
        for (Id wave=0;wave<schedule.waves.size();++wave) {
            auto touch=[&](Id id) {
                const auto& r=plan.resources().at(id-1);
                if (r.kind!=FramePlan::Kind::Image || r.lifetime!=FramePlan::Lifetime::Transient) return;
                auto& s=spans[id];
                s.first=std::min(s.first,wave);
                s.last=wave;
            };
            for (auto id:schedule.waves[wave]) {
                const auto& pass=plan.passes()[id];
                for (auto read:pass.reads) touch(read.version.resource);
                for (auto write:pass.writes) touch(write.resource);
            }
        }
    }
    struct Request { Id id; size_t bytes,alignment; };
    struct Layout {
        std::map<Id,size_t> offsets;
        size_t bytes=0,separate=0;
    };
    // Backend supplies only compatible, non-escaping images and their actual
    // device requirements. Place larger images first, filling gaps from zero.
    Layout place(std::vector<Request> requests) const {
        Layout result;
        std::sort(requests.begin(),requests.end(),[](auto a,auto b){return a.bytes>b.bytes;});
        std::multimap<size_t,Request> placed;
        for (auto r:requests) {
            if (!r.bytes || !r.alignment || r.id>=spans.size() || spans[r.id].first==FramePlan::external ||
                result.offsets.count(r.id)) throw std::invalid_argument("Invalid transient image");
            if (r.bytes>SIZE_MAX-result.separate) throw std::overflow_error("Image size");
            result.separate+=r.bytes;
            size_t start=0;
            for (auto& [offset,other]:placed) {
                if (!spans[r.id].overlaps(spans[other.id])) continue;
                if (offset>=start && offset-start>=r.bytes) break;
                size_t end=offset+other.bytes;
                if (end<=start) continue;
                size_t padding=(r.alignment-end%r.alignment)%r.alignment;
                if (padding>SIZE_MAX-end) throw std::overflow_error("Image alignment");
                start=end+padding;
            }
            if (r.bytes>SIZE_MAX-start) throw std::overflow_error("Image placement");
            placed.emplace(start,r);
            result.offsets.emplace(r.id,start);
            result.bytes=std::max(result.bytes,start+r.bytes);
        }
        return result;
    }
};
}
