#pragma once
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace fo2render {
struct CarProbeCamera {
  // Right-handed view axes in world space. The fourth row holds the camera position.
  std::array<std::array<float,4>,4> rows{};
  bool valid=false;
};
#if defined(FO2_IOS) && !defined(FO2_NO_CAR_PROBE)
void setCarProbeCamera(const CarProbeCamera&);
#endif

inline CarProbeCamera carProbeCameraFromGuest(const float* matrix) {
  CarProbeCamera result;
  for(unsigned i=0;i<16;++i)if(!std::isfinite(matrix[i]))return result;
  if(std::abs(matrix[3])+std::abs(matrix[7])+std::abs(matrix[11])+
     std::abs(matrix[15]-1.f)>.001f)return result;
  for(unsigned i=0;i<3;++i){
    for(unsigned j=i;j<3;++j){
      float dot=0;
      for(unsigned k=0;k<3;++k)dot+=matrix[i*4+k]*matrix[j*4+k];
      if(std::abs(dot-(i==j?1.f:0.f))>.02f)return result;
    }
    for(unsigned k=0;k<3;++k)result.rows[i][k]=matrix[i*4+k]*(i==2?-1.f:1.f);
    result.rows[3][i]=matrix[12+i];
  }
  result.valid=true;
  return result;
}

inline bool carProbeRequested() {
#if defined(FO2_IOS) && !defined(FO2_NO_CAR_PROBE)
  const char* view=std::getenv("FO2_DEBUG_VIEW");
  const char* option=std::getenv("FO2_CAR_PROBE");
  return view&&std::strcmp(view,"ssr")==0&&(!option||std::strcmp(option,"0")!=0);
#else
  return false;
#endif
}
}
