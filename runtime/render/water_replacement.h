#pragma once
#include "commands.h"
#include <cstdlib>
#include <stdexcept>
#include <string>
namespace fo2render {
enum class WaterLegacyBlend { Unsupported, Opaque, StraightAlpha };
inline WaterLegacyBlend waterLegacyBlend(const Raster& raster,bool srgb){
  if(srgb||raster.fill||(raster.colorMask&7)!=7)return WaterLegacyBlend::Unsupported;
  if(!raster.blendOn)return WaterLegacyBlend::Opaque;
  if(raster.blend!=BlendOp::Add)return WaterLegacyBlend::Unsupported;
  if(raster.src==Blend::One&&raster.dst==Blend::Zero)return WaterLegacyBlend::Opaque;
  if(raster.src==Blend::SrcAlpha&&raster.dst==Blend::InvSrcAlpha)return WaterLegacyBlend::StraightAlpha;
  return WaterLegacyBlend::Unsupported;
}
inline bool waterLegacyCubeDisabled(){const char* flag=std::getenv("FO2_WATER_LEGACY_CUBE");return flag&&std::string(flag)=="0";}
inline bool waterReplacementEnabled(){const char* flag=std::getenv("FO2_WATER_REPLACE_REFLECTION");return !waterLegacyCubeDisabled()&&flag&&std::string(flag)=="1";}
}
