#pragma once
#include "live.h"

namespace fo2scene {
// A submission already fixes the material, camera and render attachments.
// Absolute indices allow one vertex binding at byte zero for the entire run.
inline bool staticRange(const Item& item) {
    const auto& m=item.mesh;
    return item.vertex && !item.vertex->dynamic && item.index && !item.index->dynamic &&
           !item.motionKey && item.first()==m.minimum && m.world==identity &&
           item.validRanges() && m.minimum+m.vertices<=65535;
}

inline size_t staticRun(const std::vector<Item>& items,size_t begin,std::vector<uint16_t>& indices) {
    indices.clear();
    const auto& first=items[begin];
    if (begin+1==items.size() || !staticRange(first)) return 1;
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
    if (end-begin<2) return 1;
    indices.resize(count);
    size_t out=0;
    for (size_t i=begin;i<end;++i) {
        const auto& item=items[i];
        const auto* src=item.indices().data()+size_t(item.mesh.start)*2;
        if (out && layout.strip) {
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
    return end-begin;
}
}
