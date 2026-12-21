#include "state_decoder.h"
#include "pixel_format.h"

namespace fo2render {
namespace keys=fo2guest::keys;

void StateValues::renderValue(uint32_t key,uint32_t value) {
  fo2guest::StateDecoder::renderValue(*this,key,value);
}
void StateValues::samplerValue(uint32_t slot,uint32_t key,uint32_t value) {
  fo2guest::StateDecoder::samplerValue(*this,slot,key,value);
}
uint32_t StateValues::stageAlphaOperation(unsigned slot) const {
  return tss[slot][keys::stage::ALPHAOP];
}
void StateValues::streamRate(unsigned slot,uint32_t frequency) {
  frequencies[slot]=frequency;
  const auto count=frequency&0x3fffffffu;
  rates[slot]={frequency&keys::stream::INDEXEDDATA ? count : 0,
               frequency&keys::stream::INSTANCEDATA ? count : 0,frequency>1};
}

TextureDescriptor attachmentDescriptor(uint32_t tag,bool depth) {
  const auto format=!depth && tag==keys::format::UNKNOWN ? keys::format::A8R8G8B8 : tag;
  return {fo2guest::pixelEncoding(format),!depth,depth,format,
          depth ? keys::usage::DEPTHSTENCIL : keys::usage::RENDERTARGET,keys::pool::DEFAULT};
}

VertexLayout decodeVertexFormat(uint32_t f) {
  const auto pos=f&keys::vertex::POSITION_MASK;
  const auto count=(f&keys::vertex::TEXCOUNT_MASK)>>keys::vertex::TEXCOUNT_SHIFT;
  if ((pos!=keys::vertex::XYZ && pos!=keys::vertex::XYZRHW) || count>8) return {};
  VertexLayout layout;
  uint16_t offset=0;
  auto add=[&](Element type,VertexSemantic semantic,unsigned bytes,uint8_t index=0) {
    layout.fields.push_back({0,offset,type,semantic,index,true});
    offset+=bytes;
  };
  if (pos==keys::vertex::XYZ) add(Element::Float3,VertexSemantic::Position,12);
  else add(Element::Float4,VertexSemantic::ScreenPosition,16);
  if (f&keys::vertex::NORMAL) add(Element::Float3,VertexSemantic::Normal,12);
  if (f&keys::vertex::PSIZE) add(Element::Float1,VertexSemantic::PointSize,4);
  if (f&keys::vertex::DIFFUSE) add(Element::Color,VertexSemantic::Color,4);
  if (f&keys::vertex::SPECULAR) add(Element::Color,VertexSemantic::Color,4,1);
  constexpr unsigned components[]={2,3,4,1};
  for (unsigned i=0;i<count;++i) {
    const auto n=components[(f>>(16+2*i))&3];
    add(Element(n-1),VertexSemantic::TexCoord,n*4,i);
  }
  return layout;
}

void initializeState(StateValues& state,bool enableDepth) {
  auto &r = state.rs;
  r[keys::raster::TEXTUREFACTOR] = 0xffffffff;
  r[keys::raster::BLENDFACTOR] = 0xffffffff;
  r[keys::raster::FOGEND] = 0x3f800000;
  r[keys::raster::FOGDENSITY] = 0x3f800000;
  r[keys::raster::ZENABLE] = enableDepth;
  r[keys::raster::ZWRITEENABLE] = 1;
  r[keys::raster::ZFUNC] = keys::compare::LESSEQUAL;
  r[keys::raster::CULLMODE] = keys::cull::CCW;
  r[keys::raster::FILLMODE] = keys::fill::SOLID;
  r[keys::raster::SRCBLEND] = keys::blend::ONE;
  r[keys::raster::DESTBLEND] = keys::blend::ZERO;
  r[keys::raster::SRCBLENDALPHA] = keys::blend::ONE;
  r[keys::raster::DESTBLENDALPHA] = keys::blend::ZERO;
  r[keys::raster::BLENDOP] = r[keys::raster::BLENDOPALPHA] = keys::blendOp::ADD;
  r[keys::raster::COLORWRITEENABLE] = 15;
  r[keys::raster::ALPHAFUNC] = keys::compare::ALWAYS;
  r[keys::raster::STENCILFUNC] = keys::compare::ALWAYS;
  r[keys::raster::STENCILFAIL] = r[keys::raster::STENCILZFAIL] = r[keys::raster::STENCILPASS] =
      keys::stencilOp::KEEP;
  r[keys::raster::CCW_STENCILFUNC] = keys::compare::ALWAYS;
  r[keys::raster::CCW_STENCILFAIL] = r[keys::raster::CCW_STENCILZFAIL] =
      r[keys::raster::CCW_STENCILPASS] = keys::stencilOp::KEEP;
  r[keys::raster::STENCILMASK] = r[keys::raster::STENCILWRITEMASK] = ~0u;
  for (auto &s : state.ss) {
    s[keys::sampler::ADDRESSU] = s[keys::sampler::ADDRESSV] = s[keys::sampler::ADDRESSW] =
        keys::address::WRAP;
    s[keys::sampler::MINFILTER] = s[keys::sampler::MAGFILTER] = keys::filter::POINT;
    s[keys::sampler::MAXANISOTROPY] = 1;
  }
  for (unsigned i = 0; i < 8; ++i) {
    state.tss[i][keys::stage::TEXCOORDINDEX] = i;
    state.tss[i][keys::stage::RESULTARG] = keys::argument::CURRENT;
    state.tss[i][keys::stage::COLORARG0] = state.tss[i][keys::stage::ALPHAARG0] =
        keys::argument::CURRENT;
    state.tss[i][keys::stage::COLOROP] = i ? keys::operation::DISABLE : keys::operation::MODULATE;
    state.tss[i][keys::stage::COLORARG1] = keys::argument::TEXTURE;
    state.tss[i][keys::stage::COLORARG2] = keys::argument::CURRENT;
    state.tss[i][keys::stage::ALPHAOP] = i ? keys::operation::DISABLE : keys::operation::SELECTARG1;
    state.tss[i][keys::stage::ALPHAARG1] = keys::argument::TEXTURE;
    state.tss[i][keys::stage::ALPHAARG2] = keys::argument::CURRENT;
  }
  for (auto key : {keys::transform::WORLD, keys::transform::VIEW, keys::transform::PROJECTION}) {
    TransformMatrix m{};
    for (unsigned i = 0; i < 4; ++i)
      m.m[i][i] = 1;
    state.transforms[key] = m;
  }
  for (unsigned i=0;i<state.rs.size();++i) state.renderValue(i,state.rs[i]);
  for (unsigned i=0;i<state.ss.size();++i)
    for (unsigned j=0;j<state.ss[i].size();++j) state.samplerValue(i,j,state.ss[i][j]);
}
}
