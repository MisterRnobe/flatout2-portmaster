#pragma once
#include "live.h"
#include <algorithm>

namespace fo2scene {
// A tree slot shares one material and identity transform. Keep the resident
// vertex buffers and combine only the visible distant indices this frame.
class FoliageBatch {
    std::unordered_map<const Resource*,size_t> batches;
public:
    void append(Packet& packet,const Item& src) {
        auto& m=src.mesh;
        const unsigned end=src.first()+m.vertices;
        if (!src.vertex || !m.vb || end>65535 || m.world!=identity || m.stride!=24 ||
            m.uvOffset!=16 || !src.bounded) {
            packet.items.push_back(src);
            return;
        }
        auto it=batches.find(src.vertex.get());
        if (it==batches.end() || packet.items[it->second].mesh.triangles+m.triangles>65535) {
            Item batch{};
            batch.vertex=src.vertex;
            batch.mesh.vb=m.vb;
            batch.mesh.stride=m.stride;
            batch.mesh.uvOffset=m.uvOffset;
            batch.mesh.world=identity;
            batch.bounded=true;
            batch.staticBox=src.staticBox;
            it=batches.insert_or_assign(src.vertex.get(),packet.items.size()).first;
            packet.items.push_back(std::move(batch));
        }
        auto& dst=packet.items[it->second];
        for (int j=0;j<3;j++) {
            dst.staticBox.lo[j]=std::min(dst.staticBox.lo[j],src.staticBox.lo[j]);
            dst.staticBox.hi[j]=std::max(dst.staticBox.hi[j],src.staticBox.hi[j]);
        }
        auto& mesh=dst.mesh;
        mesh.vertices=std::max(mesh.vertices,end);
        auto& bytes=mesh.updatedIndices;
        size_t offset=bytes.size();
        mesh.triangles+=m.triangles;
        bytes.resize(offset+6*m.triangles);
        const auto* indices=src.indices().data()+2*m.start;
        // The track registry has already validated each source index.
        for (unsigned t=0;t<m.triangles;t++) {
            unsigned start=m.strip?t:3*t;
            for (unsigned j=0;j<3;j++) {
                unsigned k=m.strip && (t&1) && j<2 ? 1-j : j;
                uint16_t index;
                std::memcpy(&index,indices+2*(start+k),2);
                index=uint16_t(index+m.base);
                std::memcpy(bytes.data()+offset,&index,2);
                offset+=2;
            }
        }
    }
};
}
