#pragma once
#include "input_records.h"
#include "../render/frame_commands.h"

namespace fo2guest {
using fo2render::SurfaceTransfer;
inline SurfaceTransfer::Box transferBox(const input::Region* rect,const fo2render::Image& view) {
    if (!rect) return {0,0,view.width,view.height};
    if (rect->left<0 || rect->top<0 || rect->right<=rect->left || rect->bottom<=rect->top)
        return {};
    return {uint32_t(rect->left),uint32_t(rect->top),uint32_t(rect->right-rect->left),
            uint32_t(rect->bottom-rect->top)};
}
inline SurfaceTransfer uploadRegion(const fo2render::Image& view,const input::Region* rect,const input::Point* point) {
    const auto box=transferBox(rect,view);
    return {SurfaceTransfer::Kind::Upload,false,box,
            {point ? uint32_t(point->x) : 0,point ? uint32_t(point->y) : 0,box[2],box[3]}};
}
inline SurfaceTransfer blitRegion(const fo2render::Image& from,const input::Region* src,
                                  const fo2render::Image& to,const input::Region* dst,bool linear) {
    return {SurfaceTransfer::Kind::Blit,linear,transferBox(src,from),transferBox(dst,to)};
}
}
