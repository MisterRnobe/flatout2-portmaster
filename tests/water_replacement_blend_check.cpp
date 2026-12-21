#include "../runtime/d3d9_metal/water_shader.h"
#include "../runtime/render/water_replacement.h"
#include <cassert>
#include <cstdio>
using namespace fo2render;
int main(){
  setenv("FO2_WATER_REPLACE_REFLECTION","1",1);setenv("FO2_WATER_LEGACY_CUBE","1",1);
  assert(waterReplacementEnabled()&&!waterLegacyCubeDisabled());
  setenv("FO2_WATER_LEGACY_CUBE","0",1);assert(waterLegacyCubeDisabled()&&!waterReplacementEnabled());
  unsetenv("FO2_WATER_LEGACY_CUBE");unsetenv("FO2_WATER_REPLACE_REFLECTION");
  bool rejected=false;try{waterLegacyRemovalSource("unsupported");}catch(const std::runtime_error&){rejected=true;}assert(rejected);
  Raster r;assert(waterLegacyBlend(r,false)==WaterLegacyBlend::Opaque);
  r.blendOn=true;r.src=Blend::SrcAlpha;r.dst=Blend::InvSrcAlpha;
  assert(waterLegacyBlend(r,false)==WaterLegacyBlend::StraightAlpha);
  assert(waterLegacyBlend(r,true)==WaterLegacyBlend::Unsupported);
  r.src=Blend::One;r.dst=Blend::Zero;assert(waterLegacyBlend(r,false)==WaterLegacyBlend::Opaque);
  r.dst=Blend::InvSrcAlpha;assert(waterLegacyBlend(r,false)==WaterLegacyBlend::Unsupported);
  r.src=Blend::SrcAlpha;r.blend=BlendOp::Subtract;assert(waterLegacyBlend(r,false)==WaterLegacyBlend::Unsupported);
  r.blend=BlendOp::Add;r.colorMask=3;assert(waterLegacyBlend(r,false)==WaterLegacyBlend::Unsupported);
  r.colorMask=7;assert(waterLegacyBlend(r,false)==WaterLegacyBlend::StraightAlpha);
  r.fill=1;assert(waterLegacyBlend(r,false)==WaterLegacyBlend::Unsupported);
  std::puts("Water replacement blend gates passed");
}
