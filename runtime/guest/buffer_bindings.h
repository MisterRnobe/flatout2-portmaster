#pragma once
#include <array>
#include <cstdint>
#include <memory>

struct BackendGeometry;
namespace fo2guest {
// A live binding retains storage independently of any guest wrapper.
// The layout is also used for material routing after a synchronous call.
struct BufferBindings {
    struct Stream {
        std::shared_ptr<BackendGeometry> storage;
        uint32_t offset=0,stride=0;
        bool valid=false;
    };
    std::array<Stream,16> streams{};
    std::shared_ptr<BackendGeometry> indices;
    bool indexValid=false;

    void invalidate() {
        for (auto& s:streams) s.valid=false;
        indexValid=false;
    }
    bool redundantStream(uint32_t slot,const std::shared_ptr<BackendGeometry>& storage,
                         uint32_t offset,uint32_t stride) {
        if (slot>=streams.size()) return false;
        auto& s=streams[slot];
        if (s.valid && s.storage==storage && s.offset==offset && s.stride==stride) return true;
        s={storage,offset,stride,true};
        return false;
    }
    bool redundantIndices(const std::shared_ptr<BackendGeometry>& storage) {
        if (indexValid && indices==storage) return true;
        indices=storage;
        indexValid=true;
        return false;
    }
};
}
