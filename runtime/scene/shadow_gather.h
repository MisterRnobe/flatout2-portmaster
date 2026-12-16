#pragma once
#include "live.h"
#include <algorithm>
#include <numeric>

namespace fo2scene {
struct GatherStats {
    uint64_t surfaces=0,skipped=0,vertices=0,reused=0,indices=0,indexHits=0,early=0;
};

// Immutable track surfaces. Traverse spatially but submit in original
// surface order so cutout bindings and the index budget remain deterministic.
class ShadowTree {
    struct Node {
        Bounds box;
        uint32_t first,count,after;
    };
    std::vector<Node> nodes;
    std::vector<uint32_t> order;

    template<class Entries>
    void split(const Entries& entries,uint32_t first,uint32_t count) {
        auto box=entries[order[first]].box;
        for (auto k=first+1;k<first+count;++k) {
            const auto& b=entries[order[k]].box;
            for (unsigned j=0;j<3;++j) {
                box.lo[j]=std::min(box.lo[j],b.lo[j]);
                box.hi[j]=std::max(box.hi[j],b.hi[j]);
            }
        }
        // Keep the hierarchy conservative at the snapped cascade edges.
        unsigned axis=0;
        for (unsigned j=0;j<3;++j) {
            if (box.hi[j]-box.lo[j]>box.hi[axis]-box.lo[axis]) axis=j;
        }
        for (unsigned j=0;j<3;++j) { box.lo[j]-=.125f; box.hi[j]+=.125f; }
        auto pos=nodes.size();
        nodes.push_back({box,first,count,0});
        if (count>8) {
            auto begin=order.begin()+first;
            std::nth_element(begin,begin+count/2,begin+count,[&](auto a,auto b) {
                auto& x=entries[a].box;
                auto& y=entries[b].box;
                return x.lo[axis]+x.hi[axis]<y.lo[axis]+y.hi[axis];
            });
            split(entries,first,count/2);
            split(entries,first+count/2,count-count/2);
        }
        nodes[pos].after=uint32_t(nodes.size());
    }
public:
    template<class Entries> void build(const Entries& entries) {
        nodes.clear();
        order.clear();
        if (entries.size()<=8) return;
        for (auto& entry:entries) {
            if (entry.item.mesh.world!=identity) return;
            for (unsigned j=0;j<3;++j)
                if (!(entry.box.lo[j]>=-1e6f && entry.box.hi[j]<=1e6f &&
                      entry.box.lo[j]<=entry.box.hi[j])) return;
        }
        order.resize(entries.size());
        std::iota(order.begin(),order.end(),0u);
        split(entries,0,uint32_t(order.size()));
    }

    template<class Entries,class Visit>
    void visit(const Entries& entries,const std::array<Matrix,2>& projections,
               bool enabled,GatherStats& stats,Visit visitEntry) const {
        stats.surfaces+=entries.size();
        std::vector<uint8_t> candidates;
        if (enabled && !nodes.empty() && order.size()==entries.size()) {
            candidates.resize(order.size());
            for (size_t i=0;i<nodes.size();) {
                const auto& node=nodes[i];
                if (!cascadeMask(node.box,identity,projections)) {
                    stats.skipped+=node.count;
                    i=node.after;
                    continue;
                }
                if (node.after==i+1)
                    for (auto k=node.first;k<node.first+node.count;++k) candidates[order[k]]=1;
                ++i;
            }
        }
        for (size_t i=0;i<entries.size();++i) {
            if (!candidates.empty() && !candidates[i]) continue;
            const auto& entry=entries[i];
            auto mask=cascadeMask(entry.box,entry.item.mesh.world,projections);
            if (mask) visitEntry(entry,mask);
        }
    }
};

// The object key only selects a slot. Trust the previous scan only for
// the same live resource, revision and complete interpretation of its range.
class ShadowChecks {
    struct Range {
        std::weak_ptr<const Resource> owner;
        uint64_t revision=0;
        uint32_t first=0,count=0,layout=0;
        bool matches(const Snapshot& snapshot,uint32_t start,uint32_t n,uint32_t format) const {
            return snapshot && first==start && count==n && layout==format &&
                   revision==snapshot->revision && owner.lock()==snapshot;
        }
    };
    struct Entry {
        Range vertex,index;
        Bounds box;
    };
    std::vector<Entry> slots;
public:
    unsigned select(uint32_t object,Item& item,const std::array<Matrix,2>& projections,GatherStats& stats) {
        if (!item.validRanges()) return 0;
        if (slots.empty()) slots.resize(2048);
        auto& e=slots[(object*2654435761u)>>21];
        auto& m=item.mesh;
        stats.vertices+=m.vertices;
        stats.indices+=item.count();
        if (e.vertex.matches(item.vertex,item.first(),m.vertices,m.stride)) {
            item.staticBox=e.box;
            stats.reused+=m.vertices;
        } else {
            item.staticBox=bounds(item);
            if (item.vertex) {
                e.vertex={item.vertex,item.vertex->revision,item.first(),m.vertices,m.stride};
                e.box=item.staticBox;
            }
        }
        item.bounded=true;
        unsigned mask=cascadeMask(item.staticBox,m.world,projections);
        if (!mask) {
            stats.early+=item.count();
            return 0;
        }
        const uint32_t layout=(m.minimum<<16)|m.vertices;
        if (e.index.matches(item.index,m.start,item.count(),layout)) {
            stats.indexHits+=item.count();
        } else {
            if (!item.valid()) return 0;
            if (item.index) e.index={item.index,item.index->revision,m.start,item.count(),layout};
        }
        return mask;
    }
};
}
