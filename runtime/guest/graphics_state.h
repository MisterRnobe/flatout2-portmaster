#pragma once
#include "graphics_abi.h"
#include "material_update.h"
#include "../compat/render_state.h"
#include <stdexcept>

namespace fo2guest::gfx {
// Preserve the original numeric values for queries and state blocks.
// The renderer consumes the decoded pipeline and material properties.
struct GraphicsState : fo2render::RenderState {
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
    fo2guest::updateMaterial(properties,vertex,first,rows,count);
    unmappedRows(vertex,first,rows,count,[&](unsigned offset,const float* src,unsigned n) {
        unmapped.store(vertex,offset,src,n);
    });
  }
  static float asFloat(DWORD value) {
    float f;
    std::memcpy(&f, &value, 4);
    return f;
  }
  static fo2render::AddressMode addressMode(DWORD v) {
    using fo2render::AddressMode;
    switch (v) {
    case D3DTADDRESS_WRAP: return AddressMode::Repeat;
    case 2: return AddressMode::MirrorRepeat;
    case 4: return AddressMode::ClampToBorder;
    case 5: return AddressMode::MirrorClamp;
    default: return AddressMode::ClampToEdge;
    }
  }
  static fo2render::CullMode cullMode(DWORD v) {
    using fo2render::CullMode;
    return v==D3DCULL_CW ? CullMode::Front : v==D3DCULL_CCW ? CullMode::Back : CullMode::None;
  }
  static fo2render::Compare compareValue(DWORD v) {
    return v>=1 && v<=8 ? fo2render::Compare(v-1) : fo2render::Compare::Never;
  }
  static fo2render::Blend blendValue(DWORD v) {
    using fo2render::Blend;
    switch (v) {
    case D3DBLEND_ZERO:
      return Blend::Zero;
    case D3DBLEND_ONE:
      return Blend::One;
    case D3DBLEND_SRCCOLOR:
      return Blend::SrcColor;
    case D3DBLEND_INVSRCCOLOR:
      return Blend::InvSrcColor;
    case D3DBLEND_SRCALPHA:
      return Blend::SrcAlpha;
    case D3DBLEND_INVSRCALPHA:
      return Blend::InvSrcAlpha;
    case D3DBLEND_DESTALPHA:
      return Blend::DstAlpha;
    case D3DBLEND_INVDESTALPHA:
      return Blend::InvDstAlpha;
    case D3DBLEND_DESTCOLOR:
      return Blend::DstColor;
    case D3DBLEND_INVDESTCOLOR:
      return Blend::InvDstColor;
    case D3DBLEND_SRCALPHASAT:
      return Blend::SrcAlphaSat;
    case D3DBLEND_BLENDFACTOR:
      return Blend::Constant;
    case D3DBLEND_INVBLENDFACTOR:
      return Blend::InvConstant;
    default:
      throw std::runtime_error("Unsupported guest blend factor");
    }
  }
  void samplerValue(uint32_t slot,uint32_t key,DWORD v) {
    ss[slot][key]=v;
    auto& sm=pipeline.samplers[slot];
    switch (key) {
    case D3DSAMP_MINFILTER: sm.minLinear = v != D3DTEXF_POINT; break;
    case D3DSAMP_MAGFILTER: sm.magLinear = v != D3DTEXF_POINT; break;
    case D3DSAMP_ADDRESSU: sm.address[0]=addressMode(v); break;
    case D3DSAMP_ADDRESSV: sm.address[1]=addressMode(v); break;
    case D3DSAMP_ADDRESSW: sm.address[2]=addressMode(v); break;
    case D3DSAMP_MIPFILTER:
      sm.mipLinear=v==D3DTEXF_LINEAR;
      sm.mipEnabled=v!=D3DTEXF_NONE;
      break;
    case D3DSAMP_MAXMIPLEVEL: sm.minLod = v; break;
    case D3DSAMP_MAXANISOTROPY: sm.maxAnisotropy = v; break;
    case D3DSAMP_MIPMAPLODBIAS: sm.lodBias = asFloat(v); break;
    case D3DSAMP_SRGBTEXTURE:
      if (v) pipeline.srgbMask|=1u<<slot;
      else pipeline.srgbMask&=~(1u<<slot);
      break;
    }
  }
  void renderValue(uint32_t key,DWORD v) {
    using namespace fo2render;
    rs[key]=v;
    auto& r=pipeline.raster;
    switch (key) {
    case D3DRS_SRGBWRITEENABLE: pipeline.colorSrgb = v; break;
    case D3DRS_ZENABLE: r.depthOn = v; break;
    case D3DRS_ZWRITEENABLE: r.depthWrite = v; break;
    case D3DRS_ZFUNC: r.depthCompare = compareValue(v); break;
    case D3DRS_FILLMODE: r.fill = v != D3DFILL_SOLID; break;
    case D3DRS_COLORWRITEENABLE: r.colorMask = v; break;
    case D3DRS_ALPHABLENDENABLE: r.blendOn = v; break;
    case D3DRS_SRCBLEND: r.src = blendValue(v); break;
    case D3DRS_DESTBLEND: r.dst = blendValue(v); break;
    case D3DRS_BLENDOP: r.blend = BlendOp(std::max(1u, v) - 1); break;
    case D3DRS_SCISSORTESTENABLE: r.scissorOn = v; break;
    case D3DRS_STENCILENABLE: r.stencilOn = v; break;
    case D3DRS_STENCILFUNC: r.stencilCompare = compareValue(v); break;
    case D3DRS_STENCILFAIL: r.stencilFail = StencilOp(std::max(1u, v) - 1); break;
    case D3DRS_STENCILZFAIL: r.stencilDepthFail = StencilOp(std::max(1u, v) - 1); break;
    case D3DRS_STENCILPASS: r.stencilPass = StencilOp(std::max(1u, v) - 1); break;
    case D3DRS_TWOSIDEDSTENCILMODE: r.twoSidedStencil = v; break;
    case D3DRS_CCW_STENCILFUNC: r.backStencilCompare = compareValue(v); break;
    case D3DRS_CCW_STENCILFAIL: r.backStencilFail = StencilOp(std::max(1u, v) - 1); break;
    case D3DRS_CCW_STENCILZFAIL: r.backStencilDepthFail = StencilOp(std::max(1u, v) - 1); break;
    case D3DRS_CCW_STENCILPASS: r.backStencilPass = StencilOp(std::max(1u, v) - 1); break;
    case D3DRS_STENCILMASK: r.stencilRead = v; break;
    case D3DRS_STENCILWRITEMASK: r.stencilWrite = v; break;
    case D3DRS_STENCILREF: r.stencilRef = v; break;
    case D3DRS_DEPTHBIAS: r.depthBias = asFloat(v); break;
    case D3DRS_SLOPESCALEDEPTHBIAS: r.slopeBias = asFloat(v); break;
    case D3DRS_ALPHATESTENABLE: pipeline.alpha.enabled = v; break;
    case D3DRS_ALPHAFUNC: pipeline.alpha.compare = compareValue(v); break;
    case D3DRS_ALPHAREF: pipeline.alpha.reference = float(v & 255) / 255; break;
    case D3DRS_FOGENABLE: pipeline.fog.enabled = v; break;
    case D3DRS_FOGTABLEMODE: pipeline.fog.mode = PipelineState::FogMode(v<=3 ? v : 0); break;
    case D3DRS_FOGSTART: pipeline.fog.start = asFloat(v); break;
    case D3DRS_FOGEND: pipeline.fog.end = asFloat(v); break;
    case D3DRS_FOGDENSITY: pipeline.fog.density = asFloat(v); break;
    case D3DRS_CULLMODE: r.cull=GraphicsState::cullMode(v); break;
    case D3DRS_SEPARATEALPHABLENDENABLE: pipeline.separateAlpha=v; break;
    case D3DRS_SRCBLENDALPHA: r.srcAlpha=blendValue(v); break;
    case D3DRS_DESTBLENDALPHA: r.dstAlpha=blendValue(v); break;
    case D3DRS_BLENDOPALPHA: r.blendAlpha=BlendOp(std::max(1u,v)-1); break;
    case D3DRS_BLENDFACTOR:
      r.blendColor[0]=float((v>>16)&255)/255;
      r.blendColor[1]=float((v>>8)&255)/255;
      r.blendColor[2]=float(v&255)/255;
      r.blendColor[3]=float(v>>24)/255;
      break;
    case D3DRS_FOGCOLOR:
      pipeline.fog.color[0]=float((v>>16)&255)/255;
      pipeline.fog.color[1]=float((v>>8)&255)/255;
      pipeline.fog.color[2]=float(v&255)/255;
      break;
    }
  }
};
}
