#pragma once
#include "material.h"
#include "shader_capture.h"
#include <cstring>
namespace fo2render {
// Verified decoded RGBA8 mips from the PC track DDS files. Match the top level
// at full, half or quarter quality. The first word only avoids hashing
// unrelated textures; the full payload must match before assigning a cue.
inline MaterialCue trackSurface(uint32_t w,uint32_t h,const uint8_t* data,size_t size){
  if(!data || size<4 || w>1024 || h>1024 || size!=size_t(w)*h*4)return MaterialCue::Unknown;
  struct Mip {uint32_t first;uint64_t hash;};
  struct Asset {uint32_t width,height;MaterialCue cue;Mip mips[3];};
  static constexpr Asset assets[]={
    // stunt/textures/sdm_swimming_pool.dds
    {512,512,MaterialCue::PoolTile,{{0xbbacacacu,0xc7367c93d251523aull},{0x889c9a9cu,0xa3775b84b134ba68ull},{0xaab5b6b5u,0xaadde27ca2ec5c9eull}}},
    // stunt/textures/sdm_swimming_pool_b.dds
    {512,512,MaterialCue::PoolTile,{{0x998b8c8bu,0xeadb0c0fefc47b1cull},{0x99919291u,0xa7f2ce87b24e7beeull},{0xaa9c9e9cu,0xb8f12211aa321826ull}}},
    // stunt/textures/concrete_structure_a.dds
    {512,256,MaterialCue::Concrete,{{0xff949694u,0x906b8dbd7b85922aull},{0xff919291u,0xe561c03479803dcfull},{0xff919391u,0xe078888f92ea0741ull}}},
    // stunt/textures/concrete_structure_b.dds
    {256,256,MaterialCue::Concrete,{{0xffd8d4d3u,0x336258b5f85b6c5aull},{0xffd6d3ceu,0x04942fe082ab5fb9ull},{0xffd6d3ceu,0xb43425504556c8d1ull}}},
    // stunt/textures/sdm_concrete_structure.dds
    {512,512,MaterialCue::Concrete,{{0x99cecbceu,0x407ea3f60230f40cull},{0x88bdbebdu,0x590537739c60784cull},{0x77bdbebdu,0x51e797e5d732e961ull}}},
    // stunt/textures/sdm_road_tarmac_tile.dds
    {512,512,MaterialCue::Asphalt,{{0x55d3d4d3u,0x8c83a4e27a8c16ecull},{0x44d6cfd6u,0x44e695c7b322c6bbull},{0x44c6c7c6u,0xfa3f71a3c30c0878ull}}},
    // derby/textures/sdm_road_tarmac_tile.dds
    {512,512,MaterialCue::Asphalt,{{0x888c8a8cu,0x549841dd90b55779ull},{0x888c8e8cu,0xd551f0008e94ae95ull},{0x99919391u,0xce7c2fb1857c220eull}}},
    // canal/textures/sdm_road_tarmac.dds
    {1024,1024,MaterialCue::Asphalt,{{0x66bab8bau,0x10767b4cdf8ed51full},{0x66cecfceu,0x19c09f2cf882b4f5ull},{0x66b2b3b2u,0x437575cdfceb032cull}}},
  };
  uint32_t first;std::memcpy(&first,data,sizeof first);
  for(const auto& asset:assets){
    for(unsigned level=0;level<3;++level){
      const auto& mip=asset.mips[level];
      if(first==mip.first && w==(asset.width>>level) && h==(asset.height>>level) &&
         shaderHash(data,size)==mip.hash)return asset.cue;
    }
  }
  return MaterialCue::Unknown;
}
}
