#pragma once
#include <array>
#include <cstdint>

namespace fo2guest {
// d3dx9_30 technique layout for the verified Begin/End paths. The two
// optional pairs are independent. End restores in reverse capture order.
struct EffectScope {
    std::array<uint32_t,5> handles{};
    unsigned count=0;
    bool restore=false;

    template<class Read>
    static EffectScope decode(uint32_t technique,uint32_t flags,bool restore,Read read) {
        if (!technique || technique>UINT32_MAX-0xab || !(flags&8)) return {};
        EffectScope result;
        result.restore=restore;
        auto add=[&](uint32_t offset) { result.handles[result.count++]=read(technique+offset); };
        // A missing primary block takes the original lazy compilation path.
        auto primary=read(technique+0x98);
        if (!primary) return {};
        if (flags&0x10) { add(0xa4); add(0xa8); }
        if (flags&0x20) { add(0x9c); add(0xa0); }
        result.handles[result.count++]=primary;
        for (unsigned i=0;i<result.count;++i) {
            if (!result.handles[i]) return {};
            for (unsigned j=0;j<i;++j)
                if (result.handles[i]==result.handles[j]) return {};
        }
        if (restore) for (unsigned i=0;i<result.count/2;++i) {
            auto& opposite=result.handles[result.count-1-i];
            auto value=result.handles[i];
            result.handles[i]=opposite;
            opposite=value;
        }
        return result;
    }
};
}
