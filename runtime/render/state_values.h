#pragma once
#include "render_state.h"
#include "material_update.h"

namespace fo2render {
struct StateValues : RenderState {
  UnmappedConstants unmapped;
  bool readFloats(bool vertex,unsigned first,void* out,unsigned count) const {
    return unmapped.read(properties,vertex,first,out,count);
  }
  template<unsigned Rows> std::array<float,Rows*4> floatRows(bool vertex) const {
    static_assert(Rows<=256);
    std::array<float,Rows*4> data;
    readFloats(vertex,0,data.data(),Rows);
    return data;
  }
  void updateProperties(bool vertex,unsigned first,const float* rows,unsigned count) {
    fo2render::updateMaterial(properties,vertex,first,rows,count);
    unmappedRows(vertex,first,rows,count,[&](unsigned offset,const float* src,unsigned n) {
        unmapped.store(vertex,offset,src,n);
    });
  }

  // The input adapter keeps query values and decoded pipeline fields in sync.
  void renderValue(uint32_t key,uint32_t value);
  void samplerValue(uint32_t slot,uint32_t key,uint32_t value);
  uint32_t stageAlphaOperation(unsigned slot) const;
  void streamRate(unsigned slot,uint32_t frequency);
};
inline bool readStateValues(const StateValues& s,const StateRead& read,void* out) {
  using F=fo2render::StateField;
  if (!out) return false;
  const auto slot=read.slot,key=read.key;
  auto registers=[&](const auto& bank,unsigned width) {
    if (slot>bank.size()/width || read.count>bank.size()/width-slot) return false;
    std::memcpy(out,bank.data()+slot*width,read.count*width*4);
    return true;
  };
  switch (read.field) {
  case F::StreamRate:
    if (slot>=s.frequencies.size()) return false;
    std::memcpy(out,&s.frequencies[slot],4);break;
  case F::Material: std::memcpy(out,&s.material,sizeof s.material);break;
  case F::Transform: {
    auto it=s.transforms.find(key);
    if (it==s.transforms.end()) std::memset(out,0,sizeof(fo2render::TransformMatrix));
    else std::memcpy(out,&it->second,sizeof(fo2render::TransformMatrix));
    break;
  }
  case F::Viewport: std::memcpy(out,&s.viewport,sizeof s.viewport);break;
  case F::Scissor: std::memcpy(out,&s.scissor,sizeof s.scissor);break;
  case F::Raster:
    if (key>=s.rs.size()) return false;
    std::memcpy(out,&s.rs[key],4);break;
  case F::TextureStage:
    if (slot>=s.tss.size() || key>=s.tss[slot].size()) return false;
    std::memcpy(out,&s.tss[slot][key],4);break;
  case F::Sampler:
    if (slot>=s.ss.size() || key>=s.ss[slot].size()) return false;
    std::memcpy(out,&s.ss[slot][key],4);break;
  case F::VertexFormat: std::memcpy(out,&s.fvf,4);break;
  case F::VertexFloat: return s.readFloats(true,slot,out,read.count);
  case F::PixelFloat: return s.readFloats(false,slot,out,read.count);
  case F::VertexInt: return registers(s.vsI,4);
  case F::PixelInt: return registers(s.psI,4);
  case F::VertexBool: return registers(s.vsB,1);
  case F::PixelBool: return registers(s.psB,1);
  default: return false;
  }
  return true;
}

void initializeState(StateValues&,bool enableDepth);
VertexLayout decodeVertexFormat(uint32_t format);
}
