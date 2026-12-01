#pragma once
#include "trace_mesh.h"

namespace fo2render {
// A secondary ray without a primary-view color can still read the original
// diffuse texture. The lit VS families use albedo as an approximation there.
struct TracePropVertex {
  float u=0,v=0;
  uint32_t color=0x01ffffff, binding=0;
};
static_assert(sizeof(TracePropVertex)==16);
struct TracePropMaterial {
  std::shared_ptr<Image> image;
  uint64_t version;
  Sampler sampler;
  bool srgb=false;
  std::vector<TracePropVertex> vertices;
};
inline std::shared_ptr<TracePropMaterial> tracePropMaterial(const Draw& d,const TraceMesh& mesh){
  if(!d.vs||!d.ps||d.raster.blendOn||d.effects[0]||mesh.sourceVertices.size()!=mesh.positions.size())return {};
  // pro_skin forwards v3 to t0. Its second sampler supplies lighting;
  // retain the posed driver's actual base texture for off-camera ray hits.
  bool driver=d.vs->driverSkin && d.ps->hash==8836698353132911498ull &&
              d.ps->samplerMask==3 && d.ps->cubeSamplerMask==2;
  if(!driver&&(!d.vs->propDiffuseUV||d.ps->samplerMask!=1||d.ps->cubeSamplerMask))return {};
  const bool modulate=d.ps->hash==11867488421325537828ull;
  const bool doubleLight=d.ps->hash==9641748820781221137ull;
  if(!driver&&!modulate&&!doubleLight&&d.ps->hash!=10331496199609725521ull)return {};
  auto image=d.textures[0];
  if(!image||image==d.color||image->depth||image->parent||image->faces!=1||
     image->rgba.empty()||image->rgba[0].empty())return {};
  const Attribute *uv=nullptr,*color=nullptr;
  for(auto& a:d.attributes){
    if(a.slot==3)uv=&a;
    if(a.slot==2)color=&a;
  }
  const bool useColor=(modulate||doubleLight)&&d.vs->propVertexColor;
  auto valid=[&](const Attribute* a,size_t bytes){
    return a&&a->stream<d.streams.size()&&d.streams[a->stream]&&!d.stepRates[a->stream]&&
        uint64_t(a->offset)+bytes<=d.strides[a->stream];
  };
  if(!valid(uv,8)||(uv->type!=Element::Float2&&uv->type!=Element::Float3&&uv->type!=Element::Float4)||
     (useColor&&(!valid(color,4)||color->type!=Element::Color)))return {};
  auto result=std::make_shared<TracePropMaterial>();
  result->image=image;result->version=image->version;result->sampler=d.samplers[0];result->srgb=d.textureSrgbMask&1;
  result->vertices.reserve(mesh.positions.size());
  for(auto source:mesh.sourceVertices){
    auto read=[&](const Attribute& a,void* dst,size_t n){
      const auto& data=d.streams[a.stream]->bytes;
      const uint64_t at=uint64_t(d.offsets[a.stream])+a.offset+uint64_t(source)*d.strides[a.stream];
      if(at>data.size()||n>data.size()-at)return false;
      std::memcpy(dst,data.data()+at,n);return true;
    };
    TracePropVertex v;
    float coords[2];
    if(!read(*uv,coords,sizeof coords)||!std::isfinite(coords[0])||!std::isfinite(coords[1]))return {};
    v.u=coords[0];v.v=coords[1];
    if(useColor){
      uint8_t bgra[4];if(!read(*color,bgra,4))return {};
      // Byte 3 carries the PS multiplier. Apply it after sampling.
      v.color=uint32_t(bgra[2])|(uint32_t(bgra[1])<<8)|(uint32_t(bgra[0])<<16)|((doubleLight?2u:1u)<<24);
    }else v.color=0x01ffffffu;
    if(d.colorSrgb)v.color|=0x80000000u;
    result->vertices.push_back(v);
  }
  return result;
}
}
