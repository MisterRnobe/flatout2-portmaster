#pragma once
#include "../scene/primary_queues.h"
#include <array>
#include <cstdint>
#include <vector>

namespace fo2guest {
using SceneRecord=std::array<uint32_t,4>;

// Read-only view for one synchronous pass. The plan and its handle table
// outlive every consumer, including shadow collection during the sort.
struct SceneBucket {
    using Draw=fo2scene::PrimaryQueues::Draw;
    const std::vector<Draw>* draws=nullptr;
    const std::vector<uint32_t>* addresses=nullptr;
    size_t size() const { return draws ? draws->size() : 0; }
    bool empty() const { return !size(); }
    void clear() { *this={}; }
    SceneRecord operator[](size_t index) const {
        const auto& d=(*draws)[index];
        return {(*addresses)[d.mesh-1],d.transform ? (*addresses)[d.transform-1] : 0,d.key,d.flags};
    }
};
using SceneRecords=std::array<SceneBucket,20>;
}
