#pragma once
#include "live.h"
#include <list>

namespace fo2scene {
// A submission already fixes the material, camera and render attachments.
// Absolute indices allow one vertex binding at byte zero for the entire run.
inline bool staticRange(const Item& item) {
    const auto& m=item.mesh;
    return item.vertex && !item.vertex->dynamic && item.index && !item.index->dynamic &&
           !item.motionKey && item.first()==m.minimum && m.world==identity &&
           item.validRanges() && m.minimum+m.vertices<=65535;
}

struct StaticRun {
    size_t length=1,count=0;
};
inline StaticRun staticRun(const std::vector<Item>& items,size_t begin) {
    const auto& first=items[begin];
    if (begin+1==items.size() || !staticRange(first)) return {};
    const auto& layout=first.mesh;
    size_t end=begin, count=0;
    for (;end<items.size();++end) {
        const auto& item=items[end];
        const auto& m=item.mesh;
        if (item.vertex!=first.vertex || m.strip!=layout.strip || m.stride!=layout.stride ||
            m.uvOffset!=layout.uvOffset || !staticRange(item)) break;
        size_t extra=item.count()+(count && m.strip ? 2+(count&1) : 0);
        if (count+extra>262144) break;
        count+=extra;
    }
    if (end-begin<2) return {};
    return {end-begin,count};
}

inline void assembleIndices(const std::vector<Item>& items,size_t begin,StaticRun run,
                            std::vector<uint16_t>& indices) {
    indices.resize(run.count);
    size_t out=0;
    for (size_t i=begin;i<begin+run.length;++i) {
        const auto& item=items[i];
        const auto* src=item.indices().data()+size_t(item.mesh.start)*2;
        if (out && item.mesh.strip) {
            // Duplicate both endpoints and start the next strip on an even
            // triangle so winding and primitive order match separate draws.
            const auto last=indices[out-1];
            if (out&1) indices[out++]=last;
            indices[out++]=last;
            std::memcpy(&indices[out++],src,2);
        }
        std::memcpy(indices.data()+out,src,item.count()*2);
        out+=item.count();
    }
}

// The output depends only on topology and ordered index slices. Vertex
// bindings and material state are still resolved by the current submission.
template<class Buffer> class StaticIndexCache {
    struct Range {
        std::weak_ptr<const Resource> source;
        uint64_t revision;
        uint32_t start,count;
        bool matches(const Item& item) const {
            return start==item.mesh.start && count==item.count() && revision==item.index->revision &&
                   !source.expired() && !source.owner_before(item.index) && !item.index.owner_before(source);
        }
    };
    struct Entry {
        size_t hash,charge;
        bool strip;
        std::vector<Range> ranges;
        Buffer buffer{};
        bool matches(const Item* items,size_t n) const {
            if (strip!=items->mesh.strip || ranges.size()!=n) return false;
            for (size_t j=0;j<n;++j) if (!ranges[j].matches(items[j])) return false;
            return true;
        }
    };
    std::list<Entry> recent;
    std::unordered_map<size_t,typename std::list<Entry>::iterator> lookup;
    size_t used=0;
    const size_t budget;
    void remove(typename std::list<Entry>::iterator it) {
        used-=it->charge;
        lookup.erase(it->hash);
        recent.erase(it);
    }
public:
    explicit StaticIndexCache(size_t bytes=4u<<20):budget(bytes) {}
    StaticIndexCache(const StaticIndexCache&)=delete;
    StaticIndexCache& operator=(const StaticIndexCache&)=delete;

    // First sighting uses the frame arena. Only repeated runs earn a
    // persistent immutable buffer. A hash collision can only cause a miss.
    Buffer* find(const Item* items,StaticRun run) {
        size_t charge=run.count*sizeof(uint16_t)+run.length*sizeof(Range);
        if (charge>budget) return nullptr;
        size_t hash=items->mesh.strip;
        for (size_t i=0;i<run.length;++i) {
            const auto& item=items[i];
            hash=(hash^uintptr_t(item.index.get()))*16777619u;
            hash=(hash^item.mesh.start)*16777619u;
            hash=(hash^item.count())*16777619u;
        }
        auto found=lookup.find(hash);
        if (found!=lookup.end()) {
            auto it=found->second;
            if (it->matches(items,run.length)) {
                recent.splice(recent.begin(),recent,it);
                return &it->buffer;
            }
            remove(it);
        }
        while (used+charge>budget || recent.size()>=512) remove(std::prev(recent.end()));
        recent.push_front({hash,charge,items->mesh.strip,{}});
        auto& ranges=recent.front().ranges;
        ranges.reserve(run.length);
        for (size_t i=0;i<run.length;++i) {
            const auto& item=items[i];
            ranges.push_back({item.index,item.index->revision,item.mesh.start,item.count()});
        }
        lookup.emplace(hash,recent.begin());
        used+=charge;
        return nullptr;
    }
    void prune() {
        for (auto it=recent.begin();it!=recent.end();) {
            auto current=it++;
            for (const auto& range:current->ranges)
                if (range.source.expired()) { remove(current); break; }
        }
    }
};
}
