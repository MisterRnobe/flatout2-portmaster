#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fo2metal {
// A8 has no baseVertex. Widen the index stream so 16-bit indices can
// cross 65535, preserving the primitive restart marker on strips.
inline bool rebaseIndices(uint32_t* out, const uint8_t* src, size_t count,
                          unsigned width, int32_t base, bool strip) {
    if (width != 2 && width != 4) return false;
    const uint32_t restart = width == 2 ? UINT16_MAX : UINT32_MAX;
    for (size_t i = 0; i < count; ++i) {
        uint32_t index = 0;
        std::memcpy(&index, src + i * width, width);
        if (strip && index == restart) {
            out[i] = UINT32_MAX;
            continue;
        }
        const int64_t vertex = int64_t(index) + base;
        if (vertex < 0 || vertex > UINT32_MAX || (strip && vertex == UINT32_MAX))
            return false;
        out[i] = uint32_t(vertex);
    }
    return true;
}
}
