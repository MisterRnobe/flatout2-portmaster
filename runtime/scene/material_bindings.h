#pragma once
#include "material_inputs.h"
#include "../render/draw_state.h"

namespace fo2scene {
// Consume after the queued binds and uploads, while they still own their
// resources. No device draw, shader translation or general material scan.
inline bool bindMaterialInputs(const fo2render::DrawState& state,fo2render::Draw& d,MaterialInputs inputs) {
  for (unsigned i=0;i<4;++i) if (inputs.sampled & (1u<<i)) {
    const auto& texture=state.sampled[i];
    const auto& image=texture.image;
    if (!image) {
      // Only a genuinely empty slot can use the renderer's default image.
      if (texture.unresolved || !(inputs.allowUnbound&(1u<<i))) return false;
    } else if (!inputs.accepts(i,{image->width,image->height,image->faces,
               texture.renderTarget,image->depth || texture.depthStencil,texture.aliases(d.color)})) return false;
    d.textures[i]=image;
    state.pipeline.bindSampler(d,i);
  }
  return true;
}
}
