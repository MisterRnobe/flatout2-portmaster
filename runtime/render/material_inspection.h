#pragma once
#include "commands.h"
#include <cstring>
#include <stdexcept>

namespace fo2render {
struct SurfacePixelCounts {uint64_t pixels=0,changed=0,significant=0;};
inline constexpr size_t waterLayerBin=size_t(MaterialCue::Count);
inline constexpr size_t backgroundBin=waterLayerBin+1,invalidCueBin=backgroundBin+1;
using SurfaceHistogram=std::array<SurfacePixelCounts,invalidCueBin+1>;

// Every full-resolution pixel gets one raster label, including sky. Match
// the compositor's water coverage and depth test before looking under water.
inline SurfaceHistogram inspectMaterialSurfaces(const Bytes& material,const Bytes& opaqueDepth,
    const Bytes& waterNormals,const Bytes& waterDepth,const Bytes& baseline,const Bytes& composite){
  size_t n=material.size();
  if(n%4 || opaqueDepth.size()!=n || waterDepth.size()!=waterNormals.size() ||
     (!waterDepth.empty() && waterDepth.size()!=n) || baseline.size()!=composite.size() ||
     (!baseline.empty() && baseline.size()!=n))
    throw std::invalid_argument("Material inspection images have different extents");
  SurfaceHistogram result{};
  for(size_t i=0;i<n;i+=4){
    float z;std::memcpy(&z,opaqueDepth.data()+i,sizeof z);
    size_t cue=material[i+2];
    if(!std::isfinite(z)||z>=.9999999f)cue=backgroundBin;
    else if(cue>=waterLayerBin)cue=invalidCueBin;
    if(!waterNormals.empty()&&waterNormals[i+3]){
      float wz;std::memcpy(&wz,waterDepth.data()+i,sizeof wz);
      if(wz<=z+2e-6f)cue=waterLayerBin;
    }
    auto& row=result[cue];++row.pixels;
    if(!baseline.empty()){
      int delta=0;
      for(unsigned k=0;k<3;++k)delta=std::max(delta,std::abs(int(composite[i+k])-int(baseline[i+k])));
      row.changed+=delta>0;row.significant+=delta>=3;
    }
  }
  return result;
}
}
