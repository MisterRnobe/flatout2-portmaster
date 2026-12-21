#pragma once
#include "../render/trace_car_material.h"
#include "shader_code.h"
#include <regex>

namespace fo2render {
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
  auto v=metalSource(vs),p=metalSource(ps);
  if(vs.hash!=traceCarVS||ps.hash!=traceCarPS||shaderHash(v.data(),v.size())!=traceCarVS||
     shaderHash(p.data(),p.size())!=traceCarPS)throw std::runtime_error("Unverified RT car program");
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
