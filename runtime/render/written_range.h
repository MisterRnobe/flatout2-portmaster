#pragma once
#include <algorithm>
#include <cstddef>
#include <cstring>

namespace fo2render {
// The backing allocation starts zeroed. Track a conservative union of
// validated writes. DISCARD must leave zeros everywhere outside a new write.
class WrittenRange {
    size_t first=0, end=0;
public:
    void include(size_t offset,size_t size) {
        if (!size) return;
        first=end ? std::min(first,offset) : offset;
        end=std::max(end,offset+size);
    }
    // Skip bytes only if the caller immediately overwrites them. A guest
    // lock can inspect its destination before writing, so it skips nothing.
    size_t discard(void* storage,size_t offset=0,size_t size=0) {
        auto* data=static_cast<unsigned char*>(storage);
        size_t cleared=0;
        auto zero=[&](size_t a,size_t b) {
            if (b>a) { std::memset(data+a,0,b-a); cleared+=b-a; }
        };
        zero(first,std::min(end,offset));
        zero(std::max(first,offset+size),end);
        first=end=0;
        return cleared;
    }
};
}
