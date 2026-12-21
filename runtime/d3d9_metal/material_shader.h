#pragma once
#include "../render/material.h"
#include <stdexcept>
#include <string>
namespace fo2render {
inline std::string materialOutputSource(std::string source,bool terrainMask=false,MaterialCue surface=MaterialCue::Unknown){
  std::string mask;
  if(terrainMask)mask="t0.a*t1.a";
  // The car shader preserves the mixed base/damage texture alpha in r0.w.
  // Its separate vertex Fresnel term must not enter the receiver mask.
  else if(surface==MaterialCue::CarPaint)mask="r0.w";
  else if(surface==MaterialCue::Window||surface==MaterialCue::MaskedSpecular)mask="t0.a";
  std::string values="float4(fo2fx[24],fo2fx[25],fo2fx[26],1)";
  if(!mask.empty()){
    mask="clamp("+mask+",0.0,1.0)";
    values="float4(fo2fx[24]*"+mask+",mix(0.9,fo2fx[25],"+mask+"),fo2fx[26],"+mask+")";
  }
  if(terrainMask && (source.find("r0 = t0 * t1;")==std::string::npos ||
      source.find("r0.xyz = clamp((v0.xyz * r0.www) + r0.xyz")==std::string::npos))
    throw std::runtime_error("Terrain specular mask shader shape changed");
  if(source.find("[[color(1)]]")!=std::string::npos)throw std::runtime_error("Material output conflicts with existing color attachment 1");
  if(source.find("struct fo2_fragment_Output")!=std::string::npos){
    auto brace=source.find('{',source.find("struct fo2_fragment_Output"));
    auto ret=source.rfind("return output;");
    if(brace==std::string::npos||ret==std::string::npos)throw std::runtime_error("Unsupported structured material shader output");
    source.insert(ret,"output.fo2material="+values+";\n");
    source.insert(brace+1,"\nfloat4 fo2material [[color(1)]];\n");
  }else{
    const std::string entry="fragment float4 fo2_fragment(";
    auto at=source.find(entry),ret=source.rfind("return cur;");
    if(at==std::string::npos||ret==std::string::npos)throw std::runtime_error("Unsupported fixed material shader output");
    source.replace(ret,11,"return Fo2MaterialOutput{cur,"+values+"};");
    source.replace(at,entry.size(),"struct Fo2MaterialOutput{float4 color [[color(0)]];float4 material [[color(1)]];};\nfragment Fo2MaterialOutput fo2_fragment(");
  }
  return source;
}
}
