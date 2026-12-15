#pragma once
#include "commands.h"
#include <cstring>
#include <type_traits>

namespace fo2render {
// Float4 rows shared by the native material implementations. Keep matrix rows
// in dot-product order so no backend has to infer a matrix convention.
// Shared by glass, windows and paint. The opaque paint path also uses this
// layout for its packed reflection inputs. Its ninth row is unused.
struct alignas(16) VehicleParameters {
  float clip[4][4], world[3][4], eye[4];
  float facingBase, transmission, reserved[2];
  float ambient[3][4], highlight[4], fresnel[4];
};
struct alignas(16) DriverParameters {
  float clip[4][4], boneScale[4], ambient[3][4];
  float ambientW, reserved[3];
  // Two weighted transforms per vertex. The last valid start is row 215.
  float bones[219][4];
};
struct alignas(16) ShadowMaskParameters {
  float clip[4][4], intensity[4];
};
struct alignas(16) ShadowProjectionParameters {
  float clip[4][4], taps[4][4];
};
static_assert(sizeof(VehicleParameters)==224);
static_assert(sizeof(DriverParameters)==228*16);
static_assert(sizeof(ShadowMaskParameters)==80);
static_assert(sizeof(ShadowProjectionParameters)==128);

struct OverlayParameters {
  std::array<float,16> clip{};
  std::array<float,4> visibility{}, filterWeight{};
};

struct alignas(16) WaterParameters {
  float clip[4][4], eye[4], time[4], waves[2][4], encoding[4], frustum[4][4];
};
static_assert(sizeof(WaterParameters)==13*16);

struct alignas(16) SpriteParameters {
  float clip[4][4];
  float tint[4]={1,1,1,1};
};
struct alignas(16) LitVertexParameters {
  float clip[4][4], world[3][4], ambient[3][4];
  float eye[4], direction[4], sunlight[4], highlight[4];
  float ambientW, diffuseFloor, verticalFactor, specularCutoff;
};
struct alignas(16) LitPixelParameters {
  float modulation[4], sunlight[4];
};
static_assert(sizeof(SpriteParameters)==80);
static_assert(sizeof(LitVertexParameters)==240);
static_assert(sizeof(LitPixelParameters)==32);

template<class T> void storeParameters(Bytes& destination,const T& parameters) {
  static_assert(std::is_trivially_copyable_v<T>);
  destination.resize(sizeof(T));
  std::memcpy(destination.data(),&parameters,sizeof(T));
}
}
