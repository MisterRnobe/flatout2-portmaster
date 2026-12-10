#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace fo2render {
enum class MaterialCue : uint32_t { Unknown=0, EnvironmentCube=1, FixedSpecular=2, WorldWater=3, TerrainSpecular=4,
  CarPaint, Window, MaskedSpecular, DiffuseLighting, Glass, PoolTile, Concrete, Asphalt, CarBody, Count };
inline constexpr const char* materialCueNames[]={"unknown","environment-cube","fixed-specular","water","terrain-specular",
  "car-paint","window","masked-specular","diffuse-lighting","glass","pool-tile","concrete","asphalt","car-body"};
static_assert(sizeof(materialCueNames)/sizeof(materialCueNames[0])==unsigned(MaterialCue::Count));
static_assert(unsigned(MaterialCue::CarBody)==13); // Car probe shader material encoding.
struct MaterialHint { float reflectivity=0,roughness=1;MaterialCue cue=MaterialCue::Unknown; };
// Original pixel programs and their sampled cube slots, verified against
// the game's draw captures. Ignore cube bindings in unused slots.
inline MaterialCue rtSurfaceProgram(uint64_t hash,uint32_t sampledCubes){
  using Cue=MaterialCue;
  switch(hash){
    case 0xab68ec1bcbff82bfull: if(sampledCubes==10)return Cue::CarPaint;break;
    case 0xb20adcd636eb7f43ull: if(sampledCubes==2)return Cue::Window;break;
    case 0x63b1785cf7f3ea6full: if(sampledCubes==6)return Cue::Glass;break;
    case 0xd4b64292582e32cdull: if(sampledCubes==2)return Cue::MaskedSpecular;break;
    case 0xa1bf771791afdcf0ull:
    case 0x07aeaa6f7e326bf5ull: if(sampledCubes==2)return Cue::DiffuseLighting;break;
  }
  return Cue::Unknown;
}
// FO2 supplies the masks. These F0 and perceptual roughness presets are
// approximations for its legacy specular model.
inline MaterialHint rtSurfaceMaterial(MaterialCue cue){
  switch(cue){
    case MaterialCue::CarPaint:return {.055f,.23f,cue};
    case MaterialCue::Window:return {.04f,.12f,cue};
    case MaterialCue::Glass:return {.04f,.07f,cue};
    case MaterialCue::MaskedSpecular:return {.04f,.48f,cue};
    case MaterialCue::DiffuseLighting:return {0,1,cue};
    case MaterialCue::PoolTile:return {.045f,.28f,cue};
    case MaterialCue::Concrete:return {.035f,.82f,cue};
    case MaterialCue::Asphalt:return {.035f,.72f,cue};
    default:return {};
  }
}
inline MaterialHint classifyMaterial(uint32_t activeCubes,bool programmable,bool specularEnabled,
                                     float r,float g,float b,float power,
                                     MaterialCue cubeProgram=MaterialCue::EnvironmentCube){
  // Programmable shaders do not have to use D3DMATERIAL9 or SPECULARENABLE.
  if(!programmable&&specularEnabled&&std::isfinite(r)&&std::isfinite(g)&&std::isfinite(b)&&std::isfinite(power)&&power>0){
    float strength=std::clamp(std::max({r,g,b}),0.f,1.f);
    if(strength>0)return {strength,std::clamp(std::sqrt(2.f/(power+2)),0.f,1.f),MaterialCue::FixedSpecular};
  }
  // Some FO2 programs sample a lighting cube even on matte surfaces. In SSR
  // the caller supplies the classified program; keep the existing SSR strength
  // for known reflective programs, and let unknown opaque draws clear the mask.
  if(activeCubes){
    switch(cubeProgram){
      case MaterialCue::DiffuseLighting:return {0,1,cubeProgram};
      case MaterialCue::CarPaint: case MaterialCue::Window: case MaterialCue::Glass:
      case MaterialCue::MaskedSpecular: case MaterialCue::EnvironmentCube:
        return {.3f,.25f,cubeProgram};
      default:break;
    }
  }
  return {};
}
}
