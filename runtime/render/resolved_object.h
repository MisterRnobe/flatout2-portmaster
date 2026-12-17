#pragma once
#include "draw_state.h"
#include "group_packet.h"

namespace fo2render {
// Complete native inputs for one draw. No borrowed register spans, guest
// handles or dependence on a previously resolved object. Buffer contents
// still follow ordered uploads and must be consumed before the next write.
struct ResolvedObject {
    DrawState bindings;
    MaterialState properties;
    fo2scene::MaterialBatch range;
};

// The builder stores cumulative overrides since the last packet boundary.
// Resolve each object against the SAME pass, including after a partial
// matrix update. The backend maps storage handles to native resources.
template<class Resources>
ResolvedObject resolveObject(const DrawState& bindings,const MaterialState& properties,
                             const GroupPacket& group,const SceneObject& item,
                             const Resources& resources) {
    ResolvedObject out{bindings,properties,item.range};
    const auto& m=group.materials[item.material];
    auto& b=out.bindings;
    m.pipeline.resolve(b.pipeline);
    for (unsigned i=0;i<m.textures.size();++i)
        if (m.textures[i]) b.sampled[i]=resources.texture(*m.textures[i]);
    if (item.sampling) item.sampling->apply(b,resources);
    if (m.layout) b.layout=resources.layout(*m.layout);
    if (m.vertex) b.vertexProgram=resources.program(*m.vertex);
    if (m.pixel) b.pixelProgram=resources.program(*m.pixel);
    if (const auto& stream=item.geometry.vertices) {
        b.vertices[0]=resources.stream(stream->buffer);
        b.offsets[0]=stream->offset;
        b.strides[0]=stream->stride;
    }
    if (item.geometry.indices) {
        auto index=resources.indices(*item.geometry.indices);
        b.indexBuffer=std::move(index.first);
        b.indexBytes=index.second;
    }
    for (auto i=item.firstSlice;i<item.endSlice;++i) group.slices[i].apply(out.properties);
    return out;
}
}
