#pragma once
#include "../content/model.h"
#include <limits>

namespace fo2guest {
// Zoom's 32-bit CPU records. Handles belong to the game and are borrowed
// exactly as in the model constructor. No renderer resources are created.
struct ModelStream {
    uint32_t type,count,stride,layout,handle;
};
struct ModelSurface {
    uint32_t material,reserved,flags,layout,stride,topology;
    uint16_t vertices,triangles,indices,base,firstVertex,firstIndex;
    uint32_t vertexBuffer,indexBuffer,extra,unused;
};
static_assert(sizeof(ModelStream)==20 && sizeof(ModelSurface)==52);

inline std::optional<ModelSurface> makeSurface(const fo2content::Surface& s,
        const ModelStream& v,const ModelStream& i,uint32_t material,
        uint32_t transparent,uint32_t flags) {
    constexpr auto max=std::numeric_limits<uint16_t>::max();
    if (!material || v.type!=1 || i.type!=2 || !v.handle || !i.handle ||
        !v.stride || i.stride!=2 || !s.vertexCount || s.indexCount<3 ||
        (!s.strip && s.indexCount%3) || s.firstVertex>max || s.firstIndex>max ||
        s.vertexCount>max || s.indexCount>max ||
        s.firstVertex>=v.count || s.vertexCount>v.count-s.firstVertex ||
        s.firstIndex>=i.count || s.indexCount>i.count-s.firstIndex) return {};
    return ModelSurface{material,0,flags|0xc00u|(transparent ? 0x80000000u : 0u),
        v.layout,v.stride,s.strip ? 5u : 4u,uint16_t(s.vertexCount),
        uint16_t(s.strip ? s.indexCount-2 : s.indexCount/3),uint16_t(s.indexCount),
        0,uint16_t(s.firstVertex),uint16_t(s.firstIndex),v.handle,i.handle,0,0};
}
}
