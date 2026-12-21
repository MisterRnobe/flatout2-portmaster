#include "../runtime/d3d9_metal/legacy_indices.h"
#include <cassert>

int main() {
    using fo2metal::rebaseIndices;
    uint32_t dst[3];
    const uint16_t small[] = {2, 65534, 65535};
    const auto src = reinterpret_cast<const uint8_t*>(small);
    assert(rebaseIndices(dst, src, 3, 2, 3, true));
    assert(dst[0] == 5 && dst[1] == 65537 && dst[2] == UINT32_MAX);
    assert(rebaseIndices(dst, src+2, 2, 2, -2, false));
    assert(dst[0] == 65532 && dst[1] == 65533);
    assert(!rebaseIndices(dst, src, 1, 2, -3, false));
    const uint32_t large[] = {65537, UINT32_MAX-1, UINT32_MAX};
    const auto wide = reinterpret_cast<const uint8_t*>(large);
    assert(rebaseIndices(dst, wide, 3, 4, -1, true));
    assert(dst[0] == 65536 && dst[1] == UINT32_MAX-2 && dst[2] == UINT32_MAX);
    assert(!rebaseIndices(dst, wide, 3, 4, 1, true));
    assert(!rebaseIndices(dst, wide, 3, 4, 1, false));
    assert(!rebaseIndices(dst, wide, 3, 3, 1, false));
}
