#pragma once
#include "commands.h"
#include "../scene/material_batch.h"

namespace fo2render {
// Resolve bindings once on the render thread, after all preceding uploads.
// Keep storage alive independently of the object that supplied it. A repaired
// strip already starts at byte zero in its own transient allocation.
struct MaterialGeometry {
    std::shared_ptr<Buffer> vertices, indices;
    uint32_t offset=0, stride=0, indexBytes=0;

    bool bind(Draw& draw,const fo2scene::MaterialBatch& batch,bool rebased=false) const {
        if (!vertices || !stride || !batch.triangles || batch.triangles>UINT32_MAX/3 ||
            offset>vertices->bytes.size()) return false;
        const uint64_t capacity=(vertices->bytes.size()-offset)/stride;
        const uint64_t count=batch.count();
        const uint64_t start=rebased ? 0 : batch.start;
        if (batch.indexed) {
            if (rebased || !indices || (indexBytes!=2 && indexBytes!=4) ||
                start+count>indices->bytes.size()/indexBytes) return false;
            const int64_t first=int64_t(batch.base)+batch.minimum;
            if (first<0 || !batch.vertices || uint64_t(first)+batch.vertices>capacity) return false;
        } else if (start+count>capacity) return false;

        draw.streams[0]=vertices;
        draw.offsets[0]=offset;
        draw.strides[0]=stride;
        draw.primitive=batch.strip ? Primitive::TriangleStrip : Primitive::Triangles;
        draw.count=batch.count();
        draw.indices=batch.indexed ? indices : nullptr;
        draw.indexSize=batch.indexed ? indexBytes : 2;
        draw.indexStart=batch.indexed ? batch.start : 0;
        draw.baseVertex=batch.indexed ? batch.base : 0;
        draw.vertexStart=batch.indexed ? 0 : uint32_t(start);
        return true;
    }
};
}
