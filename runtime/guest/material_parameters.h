#pragma once
#include "../render/material_parameters.h"
#include "../scene/lit_material.h"
#include "../scene/sprites.h"
#include "../scene/overlay.h"

namespace fo2guest {
// Only the compatibility boundary knows the original constant register layout.
enum class VehicleSurface { Glass, Window, LitWindow, FadedPaint };
inline fo2render::VehicleParameters vehicleParameters(const float* vertex,VehicleSurface surface) {
  fo2render::VehicleParameters out{};
  std::memcpy(out.clip,vertex,sizeof out.clip);
  std::memcpy(out.world,vertex+4*4,sizeof out.world);
  std::memcpy(out.eye,vertex+8*4,sizeof out.eye);
  out.facingBase=vertex[15*4+2];
  if (surface==VehicleSurface::LitWindow || surface==VehicleSurface::FadedPaint)
    std::memcpy(out.ambient,vertex+17*4,sizeof out.ambient);
  std::memcpy(out.highlight,vertex+22*4,sizeof out.highlight);
  const bool glass=surface==VehicleSurface::Glass;
  if (glass) out.transmission=vertex[32*4+3];
  std::memcpy(out.fresnel,vertex+(glass ? 33 : 32)*4,sizeof out.fresnel);
  return out;
}
inline fo2render::DriverParameters driverParameters(const float* vertex) {
  fo2render::DriverParameters out{};
  std::memcpy(out.clip,vertex+33*4,sizeof out.clip);
  std::memcpy(out.boneScale,vertex+32*4,sizeof out.boneScale);
  std::memcpy(out.ambient,vertex+17*4,sizeof out.ambient);
  out.ambientW=vertex[15*4+2];
  std::memcpy(out.bones,vertex+37*4,sizeof out.bones);
  return out;
}
inline fo2render::ShadowMaskParameters shadowMaskParameters(const float* vertex) {
  fo2render::ShadowMaskParameters out{};
  std::memcpy(out.clip,vertex,sizeof out.clip);
  std::memcpy(out.intensity,vertex+32*4,sizeof out.intensity);
  return out;
}
inline fo2render::ShadowProjectionParameters shadowProjectionParameters(const float* vertex) {
  fo2render::ShadowProjectionParameters out{};
  std::memcpy(out.clip,vertex,sizeof out.clip);
  std::memcpy(out.taps,vertex+32*4,sizeof out.taps);
  return out;
}
inline std::array<float,4> driverShadowIntensity(const float* vertex) {
  std::array<float,4> out;
  std::memcpy(out.data(),vertex+95*4,sizeof out);
  return out;
}
inline std::array<float,4> shadowWeight(const float* pixel) {
  std::array<float,4> out;
  std::memcpy(out.data(),pixel+7*4,sizeof out);
  return out;
}

inline fo2render::SpriteParameters spriteParameters(const float* vertex,bool tinted) {
  fo2render::SpriteParameters out{};
  std::memcpy(out.clip,vertex,sizeof out.clip);
  if (tinted) std::memcpy(out.tint,vertex+32*4,sizeof out.tint);
  return out;
}
inline fo2render::LitVertexParameters litVertexParameters(const float* vertex,fo2scene::LitMaterial kind) {
  using Kind=fo2scene::LitMaterial;
  fo2render::LitVertexParameters out{};
  std::memcpy(out.clip,vertex,sizeof out.clip);
  std::memcpy(out.world,vertex+4*4,sizeof out.world);
  std::memcpy(out.ambient,vertex+17*4,sizeof out.ambient);
  out.ambientW=vertex[15*4+2];
  if (kind==Kind::Specular || kind==Kind::Directional)
    std::memcpy(out.direction,vertex+20*4,sizeof out.direction);
  if (kind==Kind::Directional) {
    std::memcpy(out.sunlight,vertex+21*4,sizeof out.sunlight);
    out.diffuseFloor=vertex[15*4];
  } else if (kind==Kind::Specular) {
    std::memcpy(out.eye,vertex+8*4,sizeof out.eye);
    std::memcpy(out.highlight,vertex+22*4,sizeof out.highlight);
    out.specularCutoff=vertex[32*4+3];
  } else if (kind==Kind::Scaled || kind==Kind::Sheared) {
    out.verticalFactor=vertex[32*4+3];
  }
  return out;
}
inline fo2render::LitPixelParameters litPixelParameters(const float* pixel) {
  fo2render::LitPixelParameters out{};
  std::memcpy(out.modulation,pixel+4,sizeof out.modulation);
  std::memcpy(out.sunlight,pixel+8,sizeof out.sunlight);
  return out;
}

// Read at draw time after partial writes and state-block restores. The view
// never escapes the adapter. Only the selected payload is copied into a draw.
struct MaterialReader {
  const float* vertex;
  const float* pixel;
  const float* clip(bool skinned=false) const { return vertex+(skinned ? 33*4 : 0); }
  fo2render::SpriteParameters sprite(fo2scene::Sprite kind) const {
    return spriteParameters(vertex,kind==fo2scene::Sprite::Tinted2x);
  }
  fo2render::OverlayParameters overlay(fo2scene::Overlay pass) const {
    using O=fo2scene::Overlay;
    fo2render::OverlayParameters out;
    if (pass!=O::Filter) std::memcpy(out.clip.data(),clip(),sizeof out.clip);
    if (pass==O::Filter) std::memcpy(out.filterWeight.data(),pixel+7*4,sizeof out.filterWeight);
    if (pass==O::Visibility || pass==O::AlphaVisibility)
      std::memcpy(out.visibility.data(),pixel,sizeof out.visibility);
    return out;
  }
  auto vehicle(VehicleSurface surface) const { return vehicleParameters(vertex,surface); }
  auto driver() const { return driverParameters(vertex); }
  auto driverIntensity() const { return driverShadowIntensity(vertex); }
  auto mask() const { return shadowMaskParameters(vertex); }
  auto projection() const { return shadowProjectionParameters(vertex); }
  auto weight() const { return shadowWeight(pixel); }
  auto lighting(fo2scene::LitMaterial kind) const { return litVertexParameters(vertex,kind); }
  auto modulation() const { return litPixelParameters(pixel); }
};
}
