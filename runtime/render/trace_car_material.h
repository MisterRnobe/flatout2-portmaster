#pragma once
#include "trace_mesh.h"
#include <limits>
namespace fo2render {
// First bounded hit-material family: the inspected, linear-position car body.
// No guessed skinning, material classification or previous-frame geometry.
inline constexpr uint64_t traceCarVS=2238934220545660713ull,traceCarPS=17901388520841627836ull;
struct TraceCarMaterial {
  bool nativePaint=false;
  std::shared_ptr<Shader> vs,ps;
  Bytes vsConstants,psConstants;
  // Four float4 vertex inputs in the normalizer's compact vertex order.
  std::vector<std::array<float,16>> inputs;
  std::array<std::shared_ptr<Image>,4> textures;
  std::array<uint64_t,4> versions{};
  std::array<Sampler,4> samplers;
  uint32_t srgbMask=0;
  std::array<float,64> effects{};
  float cameraDistance=std::numeric_limits<float>::infinity();
  bool current()const{
    for(unsigned i=0;i<4;++i)if(!textures[i]||textures[i]->version!=versions[i])return false;
    return true;
  }
};
inline bool traceCarDrawEligible(const Draw& d){
  return d.vs&&d.ps&&d.vs->hash==traceCarVS&&d.ps->hash==traceCarPS&&d.ps->cubeSamplerMask==10&&
     !d.raster.blendOn&&!d.effects[0]&&d.instanceCount==1&&!d.perInstanceMask&&
     d.vsConstants.size()==224&&d.psConstants.size()==32;
}
inline unsigned traceCarPriority(bool rayOnly,bool detached,bool nearVisible=false){return nearVisible?3:rayOnly?(detached?2:1):0;}
inline std::shared_ptr<const TraceCarMaterial> prepareTraceCarMaterial(const Draw& d,const TraceMesh& mesh,float distance=std::numeric_limits<float>::infinity()){
  if(!traceCarDrawEligible(d)||mesh.positions.size()>16384)return {};
  auto m=std::make_shared<TraceCarMaterial>();
  for(unsigned i=0;i<4;++i){auto t=d.textures[i];
    if(!t||t->parent||t->depth||t==d.color||t==d.depth||t->faces!=(i%2?6u:1u)||!t->width||!t->height||
       t->width>4096||t->height>4096||!t->levels||t->levels>13||t->rgba.size()<size_t(t->levels)*t->faces)return {};
    for(unsigned f=0;f<t->faces;++f)if(t->rgba[f*t->levels].size()!=size_t(t->width)*t->height*4)return {};
    m->textures[i]=t;m->versions[i]=t->version;m->samplers[i]=d.samplers[i];
  }
  // The mesh cache keys the index buffer, version, base vertex and draw range.
  const auto& sources=mesh.sourceVertices;
  if(d.count>100000 || sources.size()!=mesh.positions.size())return {};
  m->inputs.resize(sources.size());
  for(unsigned slot=0;slot<4;++slot){const Attribute* attr=nullptr;
    for(const auto& a:d.attributes)if(a.slot==slot){if(attr)return {};attr=&a;}
    if(!attr||attr->stream>=16||!d.streams[attr->stream]||d.stepRates[attr->stream])return {};
    unsigned count=0;bool color=attr->type==Element::Color;
    switch(attr->type){case Element::Float1:count=1;break;case Element::Float2:count=2;break;
      case Element::Float3:count=3;break;case Element::Float4:count=4;break;case Element::Color:count=1;break;default:return {};}
    auto stride=d.strides[attr->stream];auto& bytes=d.streams[attr->stream]->bytes;size_t n=count*4;
    if(!stride||uint64_t(attr->offset)+n>stride)return {};
    for(size_t v=0;v<sources.size();++v){uint64_t at=uint64_t(d.offsets[attr->stream])+attr->offset+uint64_t(sources[v])*stride;
      if(at>bytes.size()||n>bytes.size()-at)return {};
      float value[4]={0,0,0,1};
      // Preserve Metal's original normalized UChar4 order; the translated VS
      // performs the D3DCOLOR .zyxw swizzle itself.
      if(color)for(unsigned k=0;k<4;++k)value[k]=bytes[at+k]/255.f;
      else std::memcpy(value,bytes.data()+at,n);
      for(unsigned k=0;k<4;++k){if(!std::isfinite(value[k]))return {};m->inputs[v][slot*4+k]=value[k];}
    }
  }
  m->vs=d.vs;m->ps=d.ps;m->vsConstants=d.vsConstants;m->psConstants=d.psConstants;
  m->cameraDistance=distance;
  m->effects=d.effects;m->effects[60]=!d.rayOnly&&std::isfinite(distance)&&distance<=8?1.f:0.f;
  m->effects[0]=m->effects[3]=0;m->effects[61]=d.rayOnly&&d.rayOnlyDetached?1.f:0.f;
  m->effects[62]=d.rayOnly?1.f:0.f;m->effects[63]=d.colorSrgb?1.f:0.f;m->srgbMask=d.textureSrgbMask;
  return m;
}
// Inputs for the native layered body use the current deformed position,
// normal, damage byte and UV. Shading shares the RT hit worklist.
template<class Packet,class Item>
inline std::shared_ptr<const TraceCarMaterial> nativeTracePaint(const Packet& packet,const Item& item,float distance){
  const auto& mesh=item.mesh;
  if(mesh.stride!=36||mesh.uvOffset!=28||!item.validRanges()||mesh.vertices>16384)return {};
  auto m=std::make_shared<TraceCarMaterial>();
  m->nativePaint=true;
  const auto& maps=packet.images.body;
  m->textures={packet.images.base,maps[1],maps[0],maps[2]};
  for(unsigned i=0;i<4;++i){
    const auto& t=m->textures[i];
    if(!t||t->faces!=(i%2?6u:1u)||t->depth||t->parent)return {};
    m->versions[i]=t->version;
  }
  float transform[20]{};
  std::memcpy(transform,mesh.world.data(),64);
  std::memcpy(transform+16,packet.camera.data()+12,12);
  float lighting[8]{};
  std::memcpy(lighting,packet.lighting.ambient.data(),12);
  std::memcpy(lighting+4,packet.lighting.sun.data(),12);
  m->vsConstants.resize(sizeof transform);
  m->psConstants.resize(sizeof lighting);
  std::memcpy(m->vsConstants.data(),transform,sizeof transform);
  std::memcpy(m->psConstants.data(),lighting,sizeof lighting);
  m->cameraDistance=distance;
  m->effects[60]=distance<=8;
  m->inputs.resize(mesh.vertices);
  for(unsigned i=0;i<mesh.vertices;++i){
    const auto* v=item.vertices().data()+size_t(item.first()+i)*36;
    auto& a=m->inputs[i];
    std::memcpy(&a[0],v,12);
    std::memcpy(&a[4],v+12,12);
    a[8]=v[27]/255.f;
    std::memcpy(&a[12],v+28,8);
    for(float f:a)if(!std::isfinite(f))return {};
  }
  return m;
}
}
