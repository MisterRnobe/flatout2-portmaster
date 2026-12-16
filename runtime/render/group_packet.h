#pragma once
#include "backend.h"
#include "geometry_metrics.h"
#include <stdexcept>
#include <variant>

namespace fo2render {
// Borrow native storage through the same ordered retirement as individual
// draws. All variable-length inputs have already been copied or pinned.
// A packet inherits the pass targets and state at its position in the FIFO.
struct GroupBindings {
    MaterialBindings* bindings;
    bool restore;
};
struct GroupUpload {
    BackendGeometry* geometry;
    const void* data;
    uint32_t offset,bytes;
    bool discard;
};
using GroupStep=std::variant<StateUpdate,MaterialRun,GroupBindings,GroupUpload,DrawPacket>;
static_assert(std::is_trivially_destructible_v<GroupStep>);

// All backends can consume the same stream. A backend can also supply
// a specialized sink without changing the producer or the ring format.
struct ExecuteGroup {
    CommandContext* context;
    void operator()(const StateUpdate& u) const { backendApplyState(context,u); }
    void operator()(MaterialRun run) const { backendMaterialPass(context,run); }
    void operator()(GroupBindings b) const { backendMaterialBindings(context,b.bindings,b.restore); }
    void operator()(const DrawPacket& draw) const { backendSubmit(context,draw); }
    void operator()(const GroupUpload& u) const {
        if (auto* s=geometryMetrics()) s->storage+=u.bytes;
        if (!u.geometry->upload(u.offset,u.data,u.bytes,u.discard))
            throw std::runtime_error("Invalid queued geometry upload");
    }
};

struct GroupPacket {
    const GroupStep* steps;
    uint32_t count;

    template<class Sink> void execute(Sink&& sink) const {
        for (uint32_t i=0;i<count;++i) std::visit(sink,steps[i]);
    }
};

// One producer, one page set per in-flight frame. Sealing publishes only
// the initialized span. Growing the page directory never relocates steps.
class GroupPages {
    static constexpr unsigned capacity=1024;
    std::vector<std::unique_ptr<GroupStep[]>> pages;
    unsigned page=0,first=0,used=0;
public:
    bool empty() const { return first==used; }
    bool full() const { return used==capacity; }
    template<class T> void append(const T& step) {
        if (full()) throw std::logic_error("Seal group before advancing its page");
        if (page==pages.size()) pages.push_back(std::make_unique<GroupStep[]>(capacity));
        pages[page][used++]=step;
    }
    GroupPacket seal() {
        if (empty()) return {};
        GroupPacket packet{pages[page].get()+first,used-first};
        first=used;
        if (full()) { ++page; first=used=0; }
        return packet;
    }
    // Only after drain or the frame's Present fence.
    void reset() { page=first=used=0; }
};
}
