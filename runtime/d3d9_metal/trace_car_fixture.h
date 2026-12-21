#pragma once
#include "shader_fixture.h"
#include "shader_translation.h"
#include "../render/trace_car_material.h"
namespace fo2render {
inline Draw traceCarFixtureDraw(const char* directory = nullptr){
  const auto vertex=loadShaderFixture(0x9a37acc8fb764662ull,508,directory);
  const auto pixel=loadShaderFixture(0xab68ec1bcbff82bfull,212,directory);
  Draw d;
  if(vertex.empty() || pixel.empty())return d;
  d.vs=translateShader(vertex,true,4);
  d.ps=translateShader(pixel,false,0,10);
  if(d.vs->hash!=traceCarVS||d.ps->hash!=traceCarPS)throw std::runtime_error("RT car fixture shader identity changed");
  d.vsConstants.resize(224);d.psConstants.resize(32);
  return d;
}
}
