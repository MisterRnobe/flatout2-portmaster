#pragma once
#include <cstdint>
#include <memory>
#include <unordered_map>

namespace fo2render {
// Promote only after a stable revision has already cost a full copy in
// range uploads. The caller must pass the same owner for the entire source.
template<class Buffer> class ResidentStreams {
    struct Entry {
        std::weak_ptr<const void> owner;
        uint64_t revision,first,last;
        size_t demand=0,bytes=0;
        Buffer buffer{};
    };
    // Index draws starting two bytes into a word need a shifted copy.
    std::unordered_map<const void*,Entry> entries[2];
    size_t used=0;
    const size_t budget;
public:
    explicit ResidentStreams(size_t limit=8u<<20):budget(limit) {}
    size_t residentBytes() const { return used; }

    template<class T,class Upload>
    Buffer bind(const std::shared_ptr<T>& owner,uint64_t revision,uint64_t frame,
                size_t total,size_t offset,size_t size,Upload upload) {
        if (!owner || !revision || !size || total>(512u<<10) || offset>total ||
            size>total-offset || (offset&1)) return {};
        const size_t shift=offset&2;
        auto& table=entries[shift/2];
        auto it=table.find(owner.get());
        if (it==table.end()) {
            if (table.size()>=256) return {};
            it=table.emplace(owner.get(),Entry{owner,revision,frame,frame}).first;
        }
        auto& e=it->second;
        if (revision!=e.revision || e.owner.expired() ||
            e.owner.owner_before(owner) || owner.owner_before(e.owner)) {
            used-=e.bytes;
            e=Entry{owner,revision,frame,frame};
        }
        e.last=frame;
        if (e.buffer) return e.buffer;
        const size_t bytes=total-shift;
        if (frame!=e.first && e.demand>=bytes && bytes<=budget-used) {
            e.buffer=upload(shift,bytes);
            if (e.buffer) {
                used+=bytes;
                e.bytes=bytes;
            } else e.demand=0;
        }
        if (!e.buffer && e.demand<bytes) e.demand+=size;
        return e.buffer;
    }
    void prune(uint64_t frame) {
        for (auto& table:entries) {
            for (auto it=table.begin();it!=table.end();) {
                if (it->second.owner.expired() || frame-it->second.last>=120) {
                    used-=it->second.bytes;
                    it=table.erase(it);
                } else ++it;
            }
        }
    }
};
}
