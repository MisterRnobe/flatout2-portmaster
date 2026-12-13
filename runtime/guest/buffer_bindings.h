#pragma once
#include <cstdint>

namespace fo2guest {
// Both the lifted producer and device calls update this guest-thread cache.
// A retired handle can be reused with the same numeric value.
struct BufferBindings {
    struct Stream {
        uint32_t handle,offset,stride;
        uint64_t epoch;
        bool valid;
    } streams[4];
    uint32_t indices;
    uint64_t indexEpoch;
    bool indexValid;

    void invalidate() {
        for (auto& stream:streams) stream.valid=false;
        indexValid=false;
    }
    bool redundantStream(uint32_t slot,uint32_t handle,uint32_t offset,uint32_t stride,uint64_t epoch) {
        if (slot>=4) return false;
        auto& s=streams[slot];
        if (s.valid && s.handle==handle && s.offset==offset && s.stride==stride && s.epoch==epoch) return true;
        s={handle,offset,stride,epoch,true};
        return false;
    }
    bool redundantIndices(uint32_t handle,uint64_t epoch) {
        if (indexValid && indices==handle && indexEpoch==epoch) return true;
        indices=handle;
        indexEpoch=epoch;
        indexValid=true;
        return false;
    }
};
}
