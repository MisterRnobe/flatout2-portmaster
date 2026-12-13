#pragma once
#include "commands.h"

namespace fo2render {
// Persistent state for subsequent draws. Viewport and scissor rectangles
// follow the active target and are supplied separately by the caller.
struct PipelineState {
  Raster raster;
  bool separateAlpha=false, colorSrgb=false;
  std::array<float,11> alphaFog{};
  std::array<Sampler,16> samplers{};
  uint32_t srgbMask=0;

  bool alphaTest() const { return alphaFog[0]!=0; }

  void bindRaster(Draw& draw) const {
    draw.raster=raster;
    auto& r=draw.raster;
    // Keep the independent alpha factors for when separate blending resumes.
    if (!separateAlpha) {
      r.srcAlpha=r.src;
      r.dstAlpha=r.dst;
      r.blendAlpha=r.blend;
    }
    draw.colorSrgb=colorSrgb;
    for (unsigned i=0;i<alphaFog.size();++i) draw.effects[i]=alphaFog[i];
  }

  void bindSampler(Draw& draw,unsigned slot) const {
    const auto bit=1u<<slot;
    draw.samplers[slot]=samplers[slot];
    draw.effects[32+slot]=samplers[slot].lodBias;
    draw.textureSrgbMask=(draw.textureSrgbMask&~bit)|(srgbMask&bit);
  }
};
}
