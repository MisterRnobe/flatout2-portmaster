#pragma once
#include "state_keys.h"
#include "../render/state_values.h"
#include <stdexcept>

namespace fo2guest {
// Preserve the original numeric values for queries and state blocks.
// The renderer consumes the decoded pipeline and material properties.
struct StateDecoder : fo2render::StateValues {
  static float asFloat(uint32_t value) {
    float f;
    std::memcpy(&f, &value, 4);
    return f;
  }
  static fo2render::AddressMode addressMode(uint32_t v) {
    using fo2render::AddressMode;
    switch (v) {
    case keys::address::WRAP: return AddressMode::Repeat;
    case 2: return AddressMode::MirrorRepeat;
    case 4: return AddressMode::ClampToBorder;
    case 5: return AddressMode::MirrorClamp;
    default: return AddressMode::ClampToEdge;
    }
  }
  static fo2render::CullMode cullMode(uint32_t v) {
    using fo2render::CullMode;
    return v==keys::cull::CW ? CullMode::Front : v==keys::cull::CCW ? CullMode::Back : CullMode::None;
  }
  static fo2render::Compare compareValue(uint32_t v) {
    return v>=1 && v<=8 ? fo2render::Compare(v-1) : fo2render::Compare::Never;
  }
  static fo2render::Blend blendValue(uint32_t v) {
    using fo2render::Blend;
    switch (v) {
    case keys::blend::ZERO:
      return Blend::Zero;
    case keys::blend::ONE:
      return Blend::One;
    case keys::blend::SRCCOLOR:
      return Blend::SrcColor;
    case keys::blend::INVSRCCOLOR:
      return Blend::InvSrcColor;
    case keys::blend::SRCALPHA:
      return Blend::SrcAlpha;
    case keys::blend::INVSRCALPHA:
      return Blend::InvSrcAlpha;
    case keys::blend::DESTALPHA:
      return Blend::DstAlpha;
    case keys::blend::INVDESTALPHA:
      return Blend::InvDstAlpha;
    case keys::blend::DESTCOLOR:
      return Blend::DstColor;
    case keys::blend::INVDESTCOLOR:
      return Blend::InvDstColor;
    case keys::blend::SRCALPHASAT:
      return Blend::SrcAlphaSat;
    case keys::blend::BLENDFACTOR:
      return Blend::Constant;
    case keys::blend::INVBLENDFACTOR:
      return Blend::InvConstant;
    default:
      throw std::runtime_error("Unsupported guest blend factor");
    }
  }
  void samplerValue(uint32_t slot,uint32_t key,uint32_t v) { samplerValue(*this,slot,key,v); }
  static void samplerValue(fo2render::StateValues& state,uint32_t slot,uint32_t key,uint32_t v) {
    auto& pipeline=state.pipeline;
    auto& ss=state.ss;
    ss[slot][key]=v;
    auto& sm=pipeline.samplers[slot];
    switch (key) {
    case keys::sampler::MINFILTER: sm.minLinear = v != keys::filter::POINT; break;
    case keys::sampler::MAGFILTER: sm.magLinear = v != keys::filter::POINT; break;
    case keys::sampler::ADDRESSU: sm.address[0]=addressMode(v); break;
    case keys::sampler::ADDRESSV: sm.address[1]=addressMode(v); break;
    case keys::sampler::ADDRESSW: sm.address[2]=addressMode(v); break;
    case keys::sampler::MIPFILTER:
      sm.mipLinear=v==keys::filter::LINEAR;
      sm.mipEnabled=v!=keys::filter::NONE;
      break;
    case keys::sampler::MAXMIPLEVEL: sm.minLod = v; break;
    case keys::sampler::MAXANISOTROPY: sm.maxAnisotropy = v; break;
    case keys::sampler::MIPMAPLODBIAS: sm.lodBias = asFloat(v); break;
    case keys::sampler::SRGBTEXTURE:
      if (v) pipeline.srgbMask|=1u<<slot;
      else pipeline.srgbMask&=~(1u<<slot);
      break;
    }
  }
  void renderValue(uint32_t key,uint32_t v) { renderValue(*this,key,v); }
  static void renderValue(fo2render::StateValues& state,uint32_t key,uint32_t v) {
    auto& pipeline=state.pipeline;
    auto& rs=state.rs;
    using namespace fo2render;
    rs[key]=v;
    auto& r=pipeline.raster;
    switch (key) {
    case keys::raster::SRGBWRITEENABLE: pipeline.colorSrgb = v; break;
    case keys::raster::ZENABLE: r.depthOn = v; break;
    case keys::raster::ZWRITEENABLE: r.depthWrite = v; break;
    case keys::raster::ZFUNC: r.depthCompare = compareValue(v); break;
    case keys::raster::FILLMODE: r.fill = v != keys::fill::SOLID; break;
    case keys::raster::COLORWRITEENABLE: r.colorMask = v; break;
    case keys::raster::ALPHABLENDENABLE: r.blendOn = v; break;
    case keys::raster::SRCBLEND: r.src = blendValue(v); break;
    case keys::raster::DESTBLEND: r.dst = blendValue(v); break;
    case keys::raster::BLENDOP: r.blend = BlendOp(std::max(1u, v) - 1); break;
    case keys::raster::SCISSORTESTENABLE: r.scissorOn = v; break;
    case keys::raster::STENCILENABLE: r.stencilOn = v; break;
    case keys::raster::STENCILFUNC: r.stencilCompare = compareValue(v); break;
    case keys::raster::STENCILFAIL: r.stencilFail = StencilOp(std::max(1u, v) - 1); break;
    case keys::raster::STENCILZFAIL: r.stencilDepthFail = StencilOp(std::max(1u, v) - 1); break;
    case keys::raster::STENCILPASS: r.stencilPass = StencilOp(std::max(1u, v) - 1); break;
    case keys::raster::TWOSIDEDSTENCILMODE: r.twoSidedStencil = v; break;
    case keys::raster::CCW_STENCILFUNC: r.backStencilCompare = compareValue(v); break;
    case keys::raster::CCW_STENCILFAIL: r.backStencilFail = StencilOp(std::max(1u, v) - 1); break;
    case keys::raster::CCW_STENCILZFAIL: r.backStencilDepthFail = StencilOp(std::max(1u, v) - 1); break;
    case keys::raster::CCW_STENCILPASS: r.backStencilPass = StencilOp(std::max(1u, v) - 1); break;
    case keys::raster::STENCILMASK: r.stencilRead = v; break;
    case keys::raster::STENCILWRITEMASK: r.stencilWrite = v; break;
    case keys::raster::STENCILREF: r.stencilRef = v; break;
    case keys::raster::DEPTHBIAS: r.depthBias = asFloat(v); break;
    case keys::raster::SLOPESCALEDEPTHBIAS: r.slopeBias = asFloat(v); break;
    case keys::raster::ALPHATESTENABLE: pipeline.alpha.enabled = v; break;
    case keys::raster::ALPHAFUNC: pipeline.alpha.compare = compareValue(v); break;
    case keys::raster::ALPHAREF: pipeline.alpha.reference = float(v & 255) / 255; break;
    case keys::raster::FOGENABLE: pipeline.fog.enabled = v; break;
    case keys::raster::FOGTABLEMODE: pipeline.fog.mode = PipelineState::FogMode(v<=3 ? v : 0); break;
    case keys::raster::FOGSTART: pipeline.fog.start = asFloat(v); break;
    case keys::raster::FOGEND: pipeline.fog.end = asFloat(v); break;
    case keys::raster::FOGDENSITY: pipeline.fog.density = asFloat(v); break;
    case keys::raster::CULLMODE: r.cull=StateDecoder::cullMode(v); break;
    case keys::raster::SEPARATEALPHABLENDENABLE: pipeline.separateAlpha=v; break;
    case keys::raster::SRCBLENDALPHA: r.srcAlpha=blendValue(v); break;
    case keys::raster::DESTBLENDALPHA: r.dstAlpha=blendValue(v); break;
    case keys::raster::BLENDOPALPHA: r.blendAlpha=BlendOp(std::max(1u,v)-1); break;
    case keys::raster::BLENDFACTOR:
      r.blendColor[0]=float((v>>16)&255)/255;
      r.blendColor[1]=float((v>>8)&255)/255;
      r.blendColor[2]=float(v&255)/255;
      r.blendColor[3]=float(v>>24)/255;
      break;
    case keys::raster::FOGCOLOR:
      pipeline.fog.color[0]=float((v>>16)&255)/255;
      pipeline.fog.color[1]=float((v>>8)&255)/255;
      pipeline.fog.color[2]=float(v&255)/255;
      break;
    }
  }
};
}
