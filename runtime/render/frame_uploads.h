#pragma once
#include "live_frame_graph.h"
#include "upload_page_ranges.h"
#include <unordered_map>
#include <unordered_set>

namespace fo2render {
// One frame of immutable buffer bindings. Slices first read together on
// one page share a producer. Later writes cannot change an older slice.
class FrameUploads {
    using Id=FramePlan::Id;
    struct Buffer {
        UploadPageRanges ranges;
        Id resource=0;
        bool page=false,dirty=false;
    };
    std::unordered_map<uintptr_t,Buffer> buffers;
    std::unordered_set<Id> inputs;
    std::vector<Id> writes;
    Id fresh(LiveFrameGraph& graph) {
        auto slot=graph.buffer(FramePlan::Lifetime::Transient);
        writes.push_back(slot);
        return slot;
    }
public:
    void checkout(uintptr_t key) {
        auto& b=buffers[key];
        b={};
        b.page=true;
    }
    void append(uintptr_t key,size_t offset,size_t size,size_t capacity) {
        auto& b=buffers.at(key);
        if (!b.page) throw std::logic_error("Expected upload page");
        b.ranges.append(offset,size,capacity);
    }
    void copied(uintptr_t key) {
        auto& b=buffers[key];
        b={};
        b.dirty=true;
    }
    Id bind(LiveFrameGraph& graph,uintptr_t key,size_t offset,size_t length=1) {
        auto& b=buffers[key];
        Id slot;
        if (b.page) {
            auto& slice=b.ranges.lookup(offset,length);
            if (!slice) {
                if (!b.resource || !std::binary_search(writes.begin(),writes.end(),b.resource))
                    b.resource=fresh(graph);
                slice=b.resource;
            }
            slot=slice;
        } else {
            if (!b.resource) b.resource=b.dirty ? fresh(graph) : graph.buffer();
            slot=b.resource;
        }
        inputs.insert(slot);
        return slot;
    }
    void publish(LiveFrameGraph& graph,std::vector<Id>& samples) {
        if (!writes.empty()) {
            graph.issue({"cpu-upload",FramePlan::Operation::Upload,false,{},{},std::move(writes)},[]{});
            writes.clear();
        }
        samples.insert(samples.end(),inputs.begin(),inputs.end());
        inputs.clear();
    }
};
}
