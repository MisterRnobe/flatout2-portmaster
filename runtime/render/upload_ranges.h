#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace fo2render {
// Scoped to a single command buffer. The caller owns GPU storage through
// completion. Keep only the last uploaded range for each live CPU source.
template<class Slice> class UploadRanges {
    struct Entry {
        std::weak_ptr<const void> owner;
        uint64_t revision;
        size_t start, size;
        Slice slice;
    };
    std::unordered_map<const void*,Entry> entries;
public:
    void clear() { entries.clear(); }

    template<class T, class Upload>
    Slice bind(const std::shared_ptr<T>& owner,uint64_t revision,size_t start,size_t size,
               Upload upload) {
        if (!owner) return upload();
        auto it=entries.find(owner.get());
        if (it!=entries.end()) {
            auto& e=it->second;
            if (e.revision==revision && start>=e.start && size<=e.size &&
                start-e.start<=e.size-size && (start-e.start)%4==0 &&
                !e.owner.expired() && !e.owner.owner_before(owner) && !owner.owner_before(e.owner)) {
                auto slice=e.slice;
                slice.offset+=start-e.start;
                return slice;
            }
        }
        auto slice=upload();
        entries.insert_or_assign(owner.get(),Entry{owner,revision,start,size,slice});
        return slice;
    }
};
}
