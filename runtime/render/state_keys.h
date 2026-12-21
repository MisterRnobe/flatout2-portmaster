#pragma once
#include "commands.h"
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
namespace fo2render {
// Process-local binary keys: explicit fields avoid padding, locale formatting and
// hash-only equality. Strings retain their length, including embedded zero bytes.
template<class Sink> struct StateFields {
  void word(uint32_t v) { static_cast<Sink*>(this)->bytes(&v,sizeof v); }
  template<class T> void value(T v) { word(uint32_t(v)); }
  void real(float v) { uint32_t bits; std::memcpy(&bits,&v,sizeof(bits)); word(bits); }
  void shader(const Shader& s) {
    word(uint32_t(s.hash)); word(uint32_t(s.hash>>32)); value(s.vertex);
    word(uint32_t(s.entry.size())); static_cast<Sink*>(this)->bytes(s.entry.data(),s.entry.size());
  }
};
struct StateKeyWriter : StateFields<StateKeyWriter> {
  std::string key;
  explicit StateKeyWriter(size_t capacity) { key.reserve(capacity); }
  void bytes(const void* data,size_t n) { key.append(static_cast<const char*>(data),n); }
};

// Compare the same fields as the cold path, without constructing a key.
// A partial prefix (e.g. fewer vertex attributes) is not a match.
struct StateKeyMatch : StateFields<StateKeyMatch> {
  std::string_view remaining;
  bool equal=true;
  explicit StateKeyMatch(const std::string& key):remaining(key) {}
  void bytes(const void* data,size_t n) {
    if (!equal) return;
    if (n>remaining.size() || std::memcmp(remaining.data(),data,n)) equal=false;
    else remaining.remove_prefix(n);
  }
  bool complete() const { return equal && remaining.empty(); }
};
template<class K> void samplerFields(K& k,const Sampler& s) {
  for(auto a:s.address) k.value(a);
  k.value(s.minLinear); k.value(s.magLinear); k.value(s.mipLinear); k.value(s.mipEnabled);
  k.real(s.maxAnisotropy); k.real(s.minLod);
  // lodBias is implemented in shader constants, not MTLSamplerDescriptor.
}
template<class K> void depthFields(K& k,const Raster& r) {
  k.value(r.depthOn); k.value(r.depthWrite); k.value(r.depthCompare);
  k.value(r.stencilOn); k.value(r.stencilCompare); k.value(r.stencilFail);
  k.value(r.stencilDepthFail); k.value(r.stencilPass); k.word(r.stencilRead);
  k.word(r.stencilWrite); k.value(r.twoSidedStencil);
  if(r.twoSidedStencil) {
    k.value(r.backStencilCompare); k.value(r.backStencilFail);
    k.value(r.backStencilDepthFail); k.value(r.backStencilPass);
  }
}
template<class K> void pipelineFields(K& k,const Draw& d,const Shader& vs,const Shader& ps,
                                     uint32_t color,uint32_t depth,uint32_t material) {
  k.shader(vs); k.shader(ps);
  k.word(color); k.word(depth); k.value(d.raster.blendOn);
  k.value(d.raster.src); k.value(d.raster.dst); k.value(d.raster.srcAlpha);
  k.value(d.raster.dstAlpha); k.value(d.raster.blend); k.value(d.raster.blendAlpha);
  k.word(d.raster.colorMask); k.word(material);
  for(auto a:d.attributes) {
    if(a.stream>=d.streams.size() || a.slot>=31)
      throw std::runtime_error("Invalid Metal vertex attribute slot/stream");
    k.word(a.slot); k.word(a.stream); k.word(a.offset); k.value(a.type);
    k.word(d.strides[a.stream]); k.word((d.perInstanceMask>>a.stream)&1);
    k.word(d.stepRates[a.stream]);
  }
}
inline std::string samplerStateKey(const Sampler& s) {
  StateKeyWriter k(36); samplerFields(k,s); return std::move(k.key);
}
inline std::string depthStateKey(const Raster& r) {
  StateKeyWriter k(60); depthFields(k,r); return std::move(k.key);
}
inline std::string pipelineStateKey(const Draw& d,const Shader& ps,
                                    uint32_t color,uint32_t depth,uint32_t material) {
  StateKeyWriter k(80+d.vs->entry.size()+ps.entry.size()+28*d.attributes.size());
  pipelineFields(k,d,*d.vs,ps,color,depth,material);
  return std::move(k.key);
}

// Nodes survive unordered_map rehashes. The table owns every state until
// renderer teardown and never erases individual entries.
template<class State> class StateTable {
  using Map=std::unordered_map<std::string,State>;
  Map states;
  std::array<const typename Map::value_type*,128> recent{};
public:
  StateTable()=default;
  StateTable(const StateTable&)=delete;
  StateTable& operator=(const StateTable&)=delete;
  size_t size() const { return states.size(); }

  template<class Fields,class Create>
  State resolve(size_t hint,size_t capacity,bool enabled,uint64_t* hits,Fields fields,Create create) {
    auto& slot=recent[hint%recent.size()];
    if (enabled && slot) {
      StateKeyMatch probe(slot->first);
      fields(probe);
      if (probe.complete()) {
        if (hits) ++*hits;
        return slot->second;
      }
    }
    StateKeyWriter writer(capacity);
    fields(writer);
    auto it=states.find(writer.key);
    if (it==states.end()) {
      auto state=create(writer.key);
      it=states.emplace(std::move(writer.key),state).first;
    }
    if (enabled) slot=&*it;
    return it->second;
  }
};
// Only valid while this encoder slot has not been overwritten.
template<size_t N> class InlineConstants {
  std::array<unsigned char,N> bytes{};
  bool valid=false;
public:
  void invalidate() { valid=false; }
  bool update(const void* data) {
    if (valid && !std::memcmp(bytes.data(),data,N)) return false;
    std::memcpy(bytes.data(),data,N);
    valid=true;
    return true;
  }
};
inline std::string stateKeyHex(const std::string& key) {
  const char digits[]="0123456789abcdef";
  std::string out; out.reserve(key.size()*2);
  for(unsigned char c:key) { out+=digits[c>>4]; out+=digits[c&15]; }
  return out;
}
}
