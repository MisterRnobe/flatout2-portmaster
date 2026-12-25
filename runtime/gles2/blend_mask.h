#pragma once
#include "../render/commands.h"

namespace fo2render::gles2 {
// A rejected fragment may output zero only when the blend unit preserves
// every writable destination channel and there are no depth/stencil writes.
inline bool canBlendMask(const Raster& r, bool hasDepth) {
    if (!r.blendOn || r.stencilOn || (hasDepth && r.depthOn && r.depthWrite)) return false;
    auto keepsDestination=[](BlendOp op, Blend dst) {
        return (op==BlendOp::Add || op==BlendOp::ReverseSubtract) &&
               (dst==Blend::One || dst==Blend::InvSrcAlpha || dst==Blend::InvSrcColor);
    };
    return (!(r.colorMask&7) || keepsDestination(r.blend,r.dst)) &&
           (!(r.colorMask&8) || keepsDestination(r.blendAlpha,r.dstAlpha));
}
}
