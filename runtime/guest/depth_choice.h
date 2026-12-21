#pragma once
#include <cstdint>

namespace fo2guest {
// These tags are stored in the lifted image wrapper. Probe only formats
// the backend can actually allocate, in the engine's original order.
template<class Supports>
uint32_t chooseDepthTag(bool wide,Supports supports) {
    constexpr uint32_t tags[]={80,73,71,77,75,79};
    for (unsigned i=wide ? 2 : 0;i<6;++i)
        if (supports(tags[i])) return tags[i];
    return 0;
}
}
