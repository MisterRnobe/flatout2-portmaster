#pragma once
#include "../render/draw_state.h"
#include "../render/material_state.h"
#include "shader_registers.h"
#include "state_update.h"
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace fo2render {
// Common state and numeric values needed for queries. Concrete owners and
// the conversion of guest keys to pipeline values live at the adapter edge.
struct RenderState : DrawState, ShaderRegisters {
  MaterialState properties;
  const MaterialState& materials() const { return properties; }
  std::array<uint32_t, 256> rs{};
  std::array<std::array<uint32_t, 16>, 16> ss{};
  std::array<std::array<uint32_t, 33>, 8> tss{};
  std::array<uint32_t, 16> frequencies{};
  uint32_t fvf = 0;
  std::map<uint32_t,TransformMatrix> transforms;
  SurfaceMaterial material{};
};

struct StateMask {
  std::bitset<256> rs, vf, pf;
  std::array<std::bitset<16>, 16> ss;
  std::array<std::bitset<33>, 8> tss;
  std::bitset<16> textures, streams, frequencies, vi, pi, vb, pb;
  bool vs = false, ps = false, decl = false, fvf = false, viewport = false,
       scissor = false, indices = false, material = false;
  std::set<uint32_t> transforms;
};

// Recording edits a private copy. Reads continue to see the live state.
template<class State>
struct StateRecorder {
  State state,recordState;
  StateMask recordMask;
  bool recording=false;
  State& target() { return recording ? recordState : state; }
  bool begin() {
    if (recording) return false;
    recordState=state;
    recordMask={};
    recording=true;
    return true;
  }
  template<class Snapshot>
  bool finish(Snapshot& snapshot) {
    if (!recording) return false;
    snapshot.initialize(recordState,std::move(recordMask));
    recordState={};
    recording=false;
    return true;
  }
  // The backend handles resources and key translation. Value-only commands
  // have identical capture and replay semantics on every backend.
  bool applyValue(const StateUpdate& u) {
    using F=StateField;
    auto& dst=target();
    switch (u.field) {
    case F::Transform: case F::MultiplyTransform: {
      const auto value=readPayload<TransformMatrix>(u.data);
      auto& matrix=dst.transforms[u.key];
      if (u.field==F::Transform) matrix=value;
      else {
        TransformMatrix product{};
        for (unsigned i=0;i<4;++i)
          for (unsigned j=0;j<4;++j)
            for (unsigned k=0;k<4;++k)
              product.m[i][j]+=matrix.m[i][k]*value.m[k][j];
        matrix=product;
      }
      if (recording) recordMask.transforms.insert(u.key);
      return true;
    }
    case F::Viewport:
      dst.viewport=readPayload<Viewport>(u.data);
      if (recording) recordMask.viewport=true;
      return true;
    case F::Scissor:
      dst.scissor=readPayload<Scissor>(u.data);
      if (recording) recordMask.scissor=true;
      return true;
    case F::Material:
      dst.material=readPayload<SurfaceMaterial>(u.data);
      if (recording) recordMask.material=true;
      return true;
    case F::Raster:
      if (u.key>=dst.rs.size()) return false;
      dst.renderValue(u.key,u.value);
      if (recording) recordMask.rs[u.key]=true;
      return true;
    case F::Sampler:
      if (u.slot>=dst.ss.size() || u.key>=dst.ss[u.slot].size()) return false;
      dst.samplerValue(u.slot,u.key,u.value);
      if (recording) recordMask.ss[u.slot][u.key]=true;
      return true;
    case F::TextureStage:
      if (u.slot>=dst.tss.size() || u.key>=dst.tss[u.slot].size()) return false;
      dst.tss[u.slot][u.key]=u.value;
      if (recording) recordMask.tss[u.slot][u.key]=true;
      return true;
    case F::VertexFloat: case F::PixelFloat: {
      const bool vertex=u.field==F::VertexFloat;
      auto* data=static_cast<const float*>(u.data);
      auto& mask=vertex ? recordMask.vf : recordMask.pf;
      if (!data || u.slot>mask.size() || u.value>mask.size()-u.slot) return false;
      dst.updateProperties(vertex,u.slot,data,u.value);
      if (recording)
        for (unsigned i=0;i<u.value;++i) mask.set(u.slot+i);
      return true;
    }
    case F::VertexInt: case F::PixelInt: {
      const bool vertex=u.field==F::VertexInt;
      return ShaderRegisters::write(vertex ? dst.vsI : dst.psI,u.slot,static_cast<const int32_t*>(u.data),
                            u.value,recording ? &(vertex ? recordMask.vi : recordMask.pi) : nullptr);
    }
    case F::VertexBool: case F::PixelBool: {
      const bool vertex=u.field==F::VertexBool;
      return ShaderRegisters::write(vertex ? dst.vsB : dst.psB,u.slot,static_cast<const int32_t*>(u.data),
                            u.value,recording ? &(vertex ? recordMask.vb : recordMask.pb) : nullptr);
    }
    default: return false;
    }
  }
  StateMask allMask(StateScope type) const {
    StateMask m;
    m.rs.set();
    m.textures.set();
    for (auto &b : m.ss)
      b.set();
    for (auto &b : m.tss)
      b.set();
    if (type != StateScope::Pixel) {
      m.vs = m.decl = m.fvf = m.viewport = m.scissor = m.indices = m.material =
          true;
      m.streams.set();
      m.frequencies.set();
      m.vf.set();
      m.vi.set();
      m.vb.set();
      for (auto &t : state.transforms)
        m.transforms.insert(t.first);
    }
    if (type != StateScope::Vertex) {
      m.ps = true;
      m.pf.set();
      m.pi.set();
      m.pb.set();
    }
    return m;
  }
};

// Each edit owns just the selected values, including strong resource references.
// State supplies the slot setters so derived views stay consistent on replay.
template<class State>
class StateEdits {
  std::vector<std::function<void(State&,bool)>> edits;
public:
  void captureFrom(State& state) { for (auto& edit:edits) edit(state,true); }
  void applyTo(State& state) const { for (const auto& edit:edits) edit(state,false); }
  void initialize(const State& s,StateMask fields) {
    decltype(edits) next;
    const auto& m=fields;
    auto add=[&](auto edit) { next.emplace_back(std::move(edit)); };
    // Compile the selection once. Recapture only refreshes the stored
    // values, keeping the same slots, references and register storage.
    auto bind=[&](auto get,auto set) {
      add([get,set,value=get(s)](State& state,bool capture) mutable {
        if (capture) value=get(state);
        else set(state,value);
      });
    };
    auto memberSlot=[&](auto member) {
      bind([member](const State& src){ return src.*member; },
           [member](State& dst,const auto& value){ dst.*member=value; });
    };
    auto constants=[&](const auto& selected,auto member,unsigned width) {
      const auto& bank=s.*member;
      using T=typename std::decay_t<decltype(bank)>::value_type;
      for (unsigned i=0;i<selected.size();) {
        if (!selected[i]) { ++i; continue; }
        const unsigned first=i;
        while (i<selected.size() && selected[i]) ++i;
        std::vector<T> rows(bank.begin()+first*width,bank.begin()+i*width);
        add([member,first,width,rows=std::move(rows)](State& dst,bool capture) mutable {
          auto& target=dst.*member;
          auto* start=target.data()+first*width;
          if (capture) {
            std::copy_n(start,rows.size(),rows.begin());
            return;
          }
          std::copy(rows.begin(),rows.end(),start);
        });
      }
    };
    // Only explicit state blocks need a raw copy of the selected rows.
    auto floats=[&](bool vertex,const auto& selected) {
      for (unsigned i=0;i<selected.size();) {
        if (!selected[i]) { ++i; continue; }
        const unsigned first=i;
        while (i<selected.size() && selected[i]) ++i;
        const unsigned count=i-first;
        std::vector<float> rows(count*4);
        s.readFloats(vertex,first,rows.data(),count);
        add([vertex,first,count,rows=std::move(rows)](State& dst,bool capture) mutable {
          if (capture) dst.readFloats(vertex,first,rows.data(),count);
          else dst.updateProperties(vertex,first,rows.data(),count);
        });
      }
    };
    floats(true,m.vf);
    floats(false,m.pf);
    constants(m.vi,&State::vsI,4);
    constants(m.pi,&State::psI,4);
    constants(m.vb,&State::vsB,1);
    constants(m.pb,&State::psB,1);
    for (unsigned i=0;i<m.rs.size();++i)
      if (m.rs[i]) bind([i](const State& d){ return d.rs[i]; },
                        [i](State& d,uint32_t v){ if (d.rs[i]!=v) d.renderValue(i,v); });
    for (unsigned i=0;i<16;++i) {
      for (unsigned j=0;j<16;++j)
        if (m.ss[i][j]) bind([i,j](const State& d){ return d.ss[i][j]; },
                             [i,j](State& d,uint32_t v){ if (d.ss[i][j]!=v) d.samplerValue(i,j,v); });
      // Refresh derived image and buffer views even when the owner is unchanged.
      if (m.textures[i]) bind([i](const State& d){ return d.textures[i]; },
                              [i](State& d,const auto& v){ d.textureSlot(i,v); });
      if (m.streams[i]) bind([i](const State& d){
        return std::make_tuple(d.streams[i],d.offsets[i],d.strides[i]);
      },[i](State& d,const auto& v){
        d.streamSlot(i,std::get<0>(v),std::get<1>(v),std::get<2>(v));
      });
      if (m.frequencies[i]) bind([i](const State& d){ return d.frequencies[i]; },
                                 [i](State& d,uint32_t v){ d.streamRate(i,v); });
    }
    for (unsigned i=0;i<8;++i)
      for (unsigned j=0;j<33;++j)
        if (m.tss[i][j]) bind([i,j](const State& d){ return d.tss[i][j]; },
                              [i,j](State& d,uint32_t v){ d.tss[i][j]=v; });
    if (m.vs) bind([](const State& d){ return d.vs; },
                   [](State& d,const auto& v){ if (d.vs!=v) d.vertexSlot(v); });
    if (m.ps) bind([](const State& d){ return d.ps; },
                   [](State& d,const auto& v){ if (d.ps!=v) d.pixelSlot(v); });
    if (m.decl || m.fvf) memberSlot(&State::layout);
    if (m.decl) memberSlot(&State::declaration);
    if (m.fvf) memberSlot(&State::fvf);
    if (m.indices) bind([](const State& d){ return d.indices; },
                        [](State& d,const auto& v){ d.indexSlot(v); });
    if (m.viewport) memberSlot(&State::viewport);
    if (m.scissor) memberSlot(&State::scissor);
    if (m.material) memberSlot(&State::material);
    for (auto k:m.transforms)
      bind([k](const State& d){ return d.transforms.at(k); },
           [k](State& d,const auto& v){ d.transforms[k]=v; });
    edits.swap(next);
  }
};
}
