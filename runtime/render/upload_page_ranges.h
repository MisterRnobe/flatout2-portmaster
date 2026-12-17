#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace fo2render {
// One append-only page during one command-buffer lifetime. The caller
// starts a new epoch only after a submission boundary and pool checkout.
class UploadPageRanges {
    struct Allocation {
        size_t start,end;
        uint32_t resource=0;
    };
    std::vector<Allocation> allocations;
public:
    void append(size_t offset,size_t size,size_t capacity) {
        if (!size || offset>capacity || size>capacity-offset)
            throw std::invalid_argument("Invalid upload allocation");
        if (!allocations.empty() && offset<allocations.back().end)
            throw std::logic_error("Overlapping upload allocation");
        allocations.push_back({offset,offset+size});
    }

    // Cached geometry can bind inside the original copy. Padding and
    // adjacent allocations must never be treated as part of this block.
    uint32_t& lookup(size_t offset,size_t length=1) {
        auto it=std::upper_bound(allocations.begin(),allocations.end(),offset,
            [](size_t pos,const Allocation& a) { return pos<a.start; });
        if (it==allocations.begin()) throw std::out_of_range("Unmapped upload binding");
        --it;
        if (!length || offset>=it->end || length>it->end-offset)
            throw std::out_of_range("Upload binding outside allocation");
        return it->resource;
    }
};
}
