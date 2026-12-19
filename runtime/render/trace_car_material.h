#pragma once
#include "trace_mesh.h"
#include "shader_capture.h"
#include <regex>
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

inline std::string nativeTracePaintSource(){
  return R"MSL(
#include <metal_stdlib>
using namespace metal;
struct fo2_vertex_Uniforms {float4x4 world;float4 eye;};
struct fo2_fragment_Uniforms {float4 ambient,sun;};
struct fo2_vertex_Input {float4 v0,v1,v2,v3;};
struct PaintVaryings {float4 oT0,oT1,oT2,oT3,oD0,oD1;};
struct fo2_fragment_Input {float4 t0,t1,t2,t3,v0,v1;};
struct PaintResult {float4 oC0;};
PaintVaryings fo2_vertex(constant fo2_vertex_Uniforms& u,fo2_vertex_Input i,constant float*){
  float3 n=(u.world*float4(i.v1.xyz,0)).xyz;
  float3 eye=u.eye.xyz-(u.world*float4(i.v0.xyz,1)).xyz;
  return {float4(i.v3.xy,i.v2.x,0),float4(n,0),float4(eye,0),float4(0),float4(0),float4(0)};
}
PaintResult fo2_fragment(texture2d<float> paint,sampler a,texturecube<float> env,sampler b,
 texture2d<float> damage,sampler c,texturecube<float> sky,sampler d,
 constant fo2_fragment_Uniforms& u,fo2_fragment_Input i,constant float*,float4){
  float4 base=mix(paint.sample(a,i.t0.xy,level(0.f)),damage.sample(c,i.t0.xy,level(0.f)),saturate(i.t0.z));
  float3 n=i.t1.xyz*rsqrt(max(dot(i.t1.xyz,i.t1.xyz),1e-8f));
  float3 eye=i.t2.xyz*rsqrt(max(dot(i.t2.xyz,i.t2.xyz),1e-8f));
  float4 reflection=env.sample(b,reflect(-eye,n),level(0.f));
  float irradiance=sky.sample(d,n,level(0.f)).a;
  float coat=base.a*(.025f+.75f*powr(saturate(1-abs(dot(n,eye))),5.f));
  float3 ambient=u.ambient.rgb*(.65f+.35f*saturate(n.y));
  float3 lit=base.rgb*base.rgb*(ambient+u.sun.rgb*irradiance)*(1-coat)
            +u.sun.rgb*reflection.a*reflection.a*base.a*.55f+reflection.rgb*reflection.rgb*coat;
  return {float4(sqrt(saturate(lit)),1)};
}
)MSL";
}
inline std::string traceCarKernels();
inline std::string traceCarMaterialSource(const Shader& vs,const Shader& ps){
  if(vs.hash!=traceCarVS||ps.hash!=traceCarPS||shaderHash(vs.source.data(),vs.source.size())!=traceCarVS||
     shaderHash(ps.source.data(),ps.source.size())!=traceCarPS)throw std::runtime_error("Unverified RT car program");
  auto v=vs.source,p=ps.source;
  auto effects=p.find("{float4 fo2color=output.oC0;");auto ret=p.rfind("return output;");
  if(effects==std::string::npos||ret==std::string::npos||effects>=ret)throw std::runtime_error("RT car pixel epilogue changed");
  p.erase(effects,ret-effects); // Primary-view fog/alpha-test epilogue is inapplicable here.
  for(unsigned i=0;i<4;++i){auto from="bias(fo2fx["+std::to_string(32+i)+"])";auto at=p.find(from);
    if(at==std::string::npos)throw std::runtime_error("RT car sample layout changed");p.replace(at,from.size(),"level(0.0)");}
  auto plain=[](std::string s,const std::string& stage){
    auto at=s.find(stage+" fo2_");if(at==std::string::npos)throw std::runtime_error("RT car entry missing");s.erase(at,stage.size()+1);
    s=std::regex_replace(s,std::regex(R"(\[\[[^\]]*\]\])"),"");
    for(const char* text:{"fo2_vertex_Output output;","fo2_fragment_Output output;"}){
      auto pos=s.find(text);if(pos!=std::string::npos)s.insert(pos+std::strlen(text)-1,"{}");}
    return s;
  };
  return plain(v,"vertex")+plain(p,"fragment")+traceCarKernels();
}
inline std::string traceCarKernels(){
  return R"MSL(
struct CarVaryings {float4 t0,t1,t2,t3,v0,v1;};
struct CarHit {float4 baryConfidence;uint4 identity;};
kernel void traceCarVertices(constant fo2_vertex_Uniforms& vu [[buffer(0)]],
 constant float* fx [[buffer(2)]],device const float4* inputs [[buffer(3)]],
 device CarVaryings* output [[buffer(4)]],uint v [[thread_position_in_grid]]){
 fo2_vertex_Input i={};i.v0=inputs[v*4];i.v1=inputs[v*4+1];i.v2=inputs[v*4+2];i.v3=inputs[v*4+3];
 auto o=fo2_vertex(vu,i,fx);output[v]={o.oT0,o.oT1,o.oT2,o.oT3,o.oD0,o.oD1};
}
kernel void traceCarShade(constant fo2_fragment_Uniforms& pu [[buffer(1)]],constant float* fx [[buffer(2)]],
 device const CarVaryings* varyings [[buffer(3)]],device const uint* indices [[buffer(4)]],
 device CarHit* hits [[buffer(5)]],constant uint4& range [[buffer(6)]],device atomic_uint* counts [[buffer(7)]],
 device const uint* activePixels [[buffer(8)]],device const uint4* workRanges [[buffer(9)]],constant uint& materialIndex [[buffer(10)]],
 texture2d<float> s0_texture [[texture(0)]],sampler s0 [[sampler(0)]],
 texturecube<float> s1_texture [[texture(1)]],sampler s1 [[sampler(1)]],
 texture2d<float> s2_texture [[texture(2)]],sampler s2 [[sampler(2)]],
 texturecube<float> s3_texture [[texture(3)]],sampler s3 [[sampler(3)]],
 texture2d<float,access::write> output [[texture(4)]],uint2 p [[thread_position_in_grid]]){
 uint2 size=uint2(output.get_width(),output.get_height());
 auto work=workRanges[materialIndex];
 if(work.z){if(p.x>=work.y)return;uint pixel=activePixels[work.x+p.x];if(pixel>=size.x*size.y)return;p=uint2(pixel%size.x,pixel/size.x);}
 if(any(p>=size))return;
 auto h=hits[p.y*size.x+p.x];if(!h.identity.x)return;uint primitive=h.identity.x-1;
 if(primitive<range.x||primitive>=range.x+range.y||!isfinite(h.baryConfidence.z)||h.baryConfidence.z<=0)return;
 uint3 ix=uint3(indices[primitive*3],indices[primitive*3+1],indices[primitive*3+2])-range.z;
 if(any(ix>=range.w))return;
 auto a=varyings[ix.x],b=varyings[ix.y],c=varyings[ix.z];
 float3 w=float3(1-h.baryConfidence.x-h.baryConfidence.y,h.baryConfidence.xy);
 if(!all(isfinite(w))||any(w<-.001)||any(w>1.001))return;
 fo2_fragment_Input i={};
 i.t0=a.t0*w.x+b.t0*w.y+c.t0*w.z;i.t1=a.t1*w.x+b.t1*w.y+c.t1*w.z;
 i.t2=a.t2*w.x+b.t2*w.y+c.t2*w.z;i.t3=a.t3*w.x+b.t3*w.y+c.t3*w.z;
 i.v0=a.v0*w.x+b.v0*w.y+c.v0*w.z;i.v1=a.v1*w.x+b.v1*w.y+c.v1*w.z;
 auto shaded=fo2_fragment(s0_texture,s0,s1_texture,s1,s2_texture,s2,s3_texture,s3,pu,i,fx,float4(0,0,0,1));
 if(!all(isfinite(shaded.oC0)))return;
 float3 rgb=clamp(shaded.oC0.rgb,0.0,1.0);
 // Match the stored primary color's transfer function, as the compositor
 // reads its ordinary RGBA8 view rather than an sRGB decoding view.
 if(fx[63]>0)rgb=select(12.92*rgb,1.055*pow(rgb,float3(1.0/2.4))-.055,rgb>float3(.0031308));
 output.write(float4(rgb,h.baryConfidence.z),p);
 hits[p.y*size.x+p.x].identity.w=2u;
 atomic_fetch_add_explicit(counts+5,1u,memory_order_relaxed);
 if(h.identity.y)atomic_fetch_add_explicit(counts+6,1u,memory_order_relaxed);
 if(h.identity.y==1)atomic_fetch_add_explicit(counts+7,1u,memory_order_relaxed);
 if(fx[62]>0)atomic_fetch_add_explicit(counts+8,1u,memory_order_relaxed);
 if(fx[61]>0)atomic_fetch_add_explicit(counts+9,1u,memory_order_relaxed);
 if(fx[60]>0)atomic_fetch_add_explicit(counts+10,1u,memory_order_relaxed);
}
// One histogram/scatter visit per hit pixel, rather than a full grid per
// material. Prefix is deliberately a single bounded (<=64) serial scan.
kernel void traceCarCount(device const CarHit* hits [[buffer(0)]],device const uint* owners [[buffer(1)]],
 device atomic_uint* histogram [[buffer(2)]],constant uint4& limits [[buffer(3)]],uint pixel [[thread_position_in_grid]]){
 if(pixel>=limits.x)return;auto h=hits[pixel];
 if(!h.identity.x||!isfinite(h.baryConfidence.z)||h.baryConfidence.z<=0||h.identity.x-1>=limits.y)return;
 uint material=owners[h.identity.x-1];if(material<limits.z)atomic_fetch_add_explicit(histogram+material,1u,memory_order_relaxed);
}
kernel void traceCarPrefix(device atomic_uint* histogram [[buffer(0)]],device uint4* ranges [[buffer(1)]],
 device uint* indirect [[buffer(2)]],constant uint4& limits [[buffer(3)]],uint tid [[thread_position_in_grid]]){
 if(tid)return;uint offset=0;
 for(uint i=0;i<limits.z;++i){uint count=atomic_load_explicit(histogram+i,memory_order_relaxed);
  count=min(count,limits.x-offset);ranges[i]=uint4(offset,count,1,0);offset+=count;
  indirect[i*3]=max(1u,(count+limits.w-1)/limits.w);indirect[i*3+1]=1;indirect[i*3+2]=1;
 }
}
kernel void traceCarScatter(device const CarHit* hits [[buffer(0)]],device const uint* owners [[buffer(1)]],
 device atomic_uint* cursors [[buffer(2)]],device const uint4* ranges [[buffer(3)]],device uint* pixels [[buffer(4)]],
 constant uint4& limits [[buffer(5)]],uint pixel [[thread_position_in_grid]]){
 if(pixel>=limits.x)return;auto h=hits[pixel];
 if(!h.identity.x||!isfinite(h.baryConfidence.z)||h.baryConfidence.z<=0||h.identity.x-1>=limits.y)return;
 uint material=owners[h.identity.x-1];if(material>=limits.z)return;
 uint slot=atomic_fetch_add_explicit(cursors+material,1u,memory_order_relaxed);auto range=ranges[material];
 if(slot<range.y&&range.x+slot<limits.x)pixels[range.x+slot]=pixel;
}
)MSL";
}
}
