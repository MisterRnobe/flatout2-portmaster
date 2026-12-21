#pragma once
#include "material.h"
#include <algorithm>
#include <cstdlib>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
namespace fo2render {
inline constexpr MaterialHint worldWaterMaterial(){return {.04f,.08f,MaterialCue::WorldWater};}
// Visibility control for diagnostic puddle tests, separate from Fresnel/F0.
// Ordinary gameplay defaults to unit gain; invalid input never reaches MSL.
inline float parseWaterReflectionGain(const char* value){
  if(!value||!*value)return 1;
  char* end=nullptr;float gain=std::strtof(value,&end);
  if(end==value||*end||!std::isfinite(gain))return 1;
  return std::max(1.f,std::min(8.f,gain));
}
inline float waterReflectionGain(){static const float gain=parseWaterReflectionGain(std::getenv("FO2_WATER_REFLECTION_GAIN"));return gain;}
// Verified against the user's pro_water.sha (shader-library entry 26 / ID 25)
// and its captured 164-byte ps.1.1 program. Never classify a generic 2D shader.
inline bool worldWaterBytecode(uint64_t hash,size_t bytes){
  return hash==0xf65220e267055268ull && bytes==164;
}
inline constexpr unsigned worldWaterDisableReflectionSlot=57;
inline bool worldWaterProgram(uint64_t hash,size_t bytes,uint32_t activeCubes,bool premultiplied,
                              bool depthTest,bool depthWrite,bool alphaTest,bool stencil){
  return worldWaterBytecode(hash,bytes)&&(activeCubes&12)==12&&premultiplied&&
      depthTest&&!depthWrite&&!alphaTest&&!stencil;
}
inline bool waterViewBasis(const float* matrix,std::array<float,9>& basis){
  for(unsigned i=0;i<16;++i)if(!std::isfinite(matrix[i]))return false;
  for(unsigned row=0;row<3;++row){unsigned source=row==2?3:row;double length=0;
    for(unsigned k=0;k<3;++k)length+=double(matrix[source*4+k])*matrix[source*4+k];
    if(length<1e-12)return false;
    for(unsigned k=0;k<3;++k)basis[row*3+k]=float(matrix[source*4+k]/std::sqrt(length))*(row==2?-1:1);
  }
  return true;
}
}
