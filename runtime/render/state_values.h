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
void initializeState(StateValues&,bool enableDepth);
VertexLayout decodeVertexFormat(uint32_t format);
}
