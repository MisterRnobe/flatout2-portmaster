#pragma once
#include "commands.h"

namespace fo2render {
// Persistent state for subsequent draws. Viewport and scissor rectangles
// follow the active target and are supplied separately by the caller.
struct PipelineState {
  enum class FogMode { Vertex, Exponential, ExponentialSquared, Linear };
  Raster raster;
  bool separateAlpha=false, colorSrgb=false;
  struct {
    bool enabled=false;
    Compare compare=Compare::Never;
    float reference=0;
  } alpha;
  struct {
    bool enabled=false;
    FogMode mode=FogMode::Vertex;
    float start=0, end=0, density=0;
    std::array<float,3> color{};
  } fog;
  std::array<Sampler,16> samplers{};
  uint32_t srgbMask=0;

  bool alphaTest() const { return alpha.enabled; }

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
    // Uniform layout shared with the precompiled material shaders.
    auto& fx=draw.effects;
    fx[0]=alpha.enabled;
    fx[1]=float(unsigned(alpha.compare)+1);
    fx[2]=alpha.reference;
    fx[3]=fog.enabled;
    fx[4]=float(fog.mode);
    fx[5]=fog.start;
    fx[6]=fog.end;
    fx[7]=fog.density;
    for (unsigned i=0;i<3;++i) fx[8+i]=fog.color[i];
  }

  void bindSampler(Draw& draw,unsigned slot) const {
    const auto bit=1u<<slot;
    draw.samplers[slot]=samplers[slot];
    draw.effects[32+slot]=samplers[slot].lodBias;
    draw.textureSrgbMask=(draw.textureSrgbMask&~bit)|(srgbMask&bit);
  }
};
}
