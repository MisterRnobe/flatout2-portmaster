#pragma once
#include "../render/display.h"
#include "display_records.h"
#include "display_flags.h"
#include "pixel_keys.h"
#include <cstring>

namespace fo2guest::display {
using fo2render::DisplayProfile;
constexpr int32_t invalidOutput=int32_t(0x80004003u);

// Serialize only at the guest boundary. The original mode, identity and
// capabilities records can begin at a four-byte aligned stack address.
inline int32_t mode(const DisplayProfile& profile,uint32_t index,uint32_t format,Mode* out) {
    if (!out || index>=profile.modeCount()) return keys::status::INVALIDCALL;
    *out={profile.width,profile.height,profile.refreshHz,format};
    return 0;
}

inline int32_t identity(const DisplayProfile& profile,Identity* out) {
    if (!out) return invalidOutput;
    std::memset(out,0,sizeof *out);
    std::strncpy(out->Driver,profile.driver,sizeof out->Driver-1);
    std::strncpy(out->Description,profile.description,sizeof out->Description-1);
    std::strncpy(out->DeviceName,profile.name,sizeof out->DeviceName-1);
    out->VendorId=profile.vendor;
    out->WHQLLevel=1;
    return 0;
}

inline bool depth(const DisplayProfile& profile,uint32_t format) {
    switch (format) {
    case keys::format::D16: return profile.depth16;
    case keys::format::D32: return profile.depth32;
    case keys::format::D24X8: return profile.depth24;
    case keys::format::D24S8: return profile.depth24Stencil8;
    default: return false;
    }
}

inline int32_t format(const DisplayProfile& profile,uint32_t tag,uint32_t type,uint32_t usage) {
    if (type==keys::resource::VOLUMETEXTURE) return keys::status::NOTAVAILABLE;
    switch (tag) {
    case keys::format::A8R8G8B8: case keys::format::X8R8G8B8: case keys::format::A8B8G8R8:
    case keys::format::R5G6B5: case keys::format::A1R5G5B5: case keys::format::X1R5G5B5:
    case keys::format::A4R4G4B4: case keys::format::A8: case keys::format::L8: case keys::format::A8L8:
    case keys::format::DXT1: case keys::format::DXT3: case keys::format::DXT5:
        return 0;
    }
    // Preserve the bridge's decoded RGBA fallback for sampled images.
    if (tag>=keys::format::DXT1 && tag<=keys::format::DXT5 &&
        !(usage&(keys::usage::RENDERTARGET|keys::usage::DEPTHSTENCIL)) &&
        (type==keys::resource::TEXTURE || type==keys::resource::CUBETEXTURE || type==keys::resource::SURFACE))
        return 0;
    return depth(profile,tag) ? 0 : keys::status::NOTAVAILABLE;
}

inline int32_t samples(const DisplayProfile& profile,uint32_t type,uint32_t* quality) {
    const bool supported=type==keys::samples::NONE && profile.supportsSamples(1);
    if (quality) *quality=supported ? 1 : 0;
    return supported ? 0 : keys::status::NOTAVAILABLE;
}

inline int32_t caps(const DisplayProfile& profile,uint32_t Adapter,uint32_t DeviceType,Capabilities* pCaps) {
  if (!pCaps)
    return keys::status::INVALIDCALL;
  std::memset(pCaps, 0, sizeof(*pCaps));
  pCaps->DeviceType = DeviceType;
  pCaps->AdapterOrdinal = Adapter;
  pCaps->Caps2 = keys::displayCaps::CANRENDERWINDOWED | keys::displayCaps::FULLSCREENGAMMA;
  pCaps->PresentationIntervals =
      keys::present::INTERVAL_IMMEDIATE | keys::present::INTERVAL_ONE;
  pCaps->DevCaps =
      keys::deviceCaps::EXECUTESYSTEMMEMORY | keys::deviceCaps::EXECUTEVIDEOMEMORY |
      keys::deviceCaps::TLVERTEXSYSTEMMEMORY | keys::deviceCaps::TLVERTEXVIDEOMEMORY |
      keys::deviceCaps::HWTRANSFORMANDLIGHT | keys::deviceCaps::CANRENDERAFTERFLIP;
  pCaps->PrimitiveMiscCaps =
      keys::primitiveCaps::CULLNONE | keys::primitiveCaps::CULLCW | keys::primitiveCaps::CULLCCW |
      keys::primitiveCaps::COLORWRITEENABLE | keys::primitiveCaps::BLENDOP;
  pCaps->RasterCaps = keys::rasterCaps::ZTEST | keys::rasterCaps::FOGVERTEX |
                      keys::rasterCaps::FOGTABLE | keys::rasterCaps::MIPMAPLODBIAS |
                      keys::rasterCaps::SCISSORTEST | keys::rasterCaps::DEPTHBIAS |
                      keys::rasterCaps::SLOPESCALEDEPTHBIAS;
  pCaps->ZCmpCaps = 0xFF;
  pCaps->SrcBlendCaps = 0x1FFF;
  pCaps->DestBlendCaps = 0x1FFF;
  pCaps->AlphaCmpCaps = 0xFF;
  pCaps->ShadeCaps = keys::shadeCaps::COLORGOURAUDRGB |
                     keys::shadeCaps::SPECULARGOURAUDRGB |
                     keys::shadeCaps::ALPHAGOURAUDBLEND | keys::shadeCaps::FOGGOURAUD;
  pCaps->TextureCaps = keys::textureCaps::PERSPECTIVE | keys::textureCaps::POW2 |
                       keys::textureCaps::NONPOW2CONDITIONAL |
                       keys::textureCaps::ALPHA | keys::textureCaps::CUBEMAP |
                       keys::textureCaps::MIPMAP | keys::textureCaps::MIPCUBEMAP |
                       keys::textureCaps::PROJECTED;
  pCaps->CubeTextureFilterCaps = pCaps->TextureFilterCaps =
      keys::filterCaps::MINFPOINT | keys::filterCaps::MINFLINEAR |
      keys::filterCaps::MAGFPOINT | keys::filterCaps::MAGFLINEAR |
      keys::filterCaps::MIPFPOINT | keys::filterCaps::MIPFLINEAR |
      keys::filterCaps::MINFANISOTROPIC | keys::filterCaps::MAGFANISOTROPIC;
  pCaps->TextureAddressCaps = keys::addressCaps::WRAP | keys::addressCaps::MIRROR |
                              keys::addressCaps::CLAMP |
                              keys::addressCaps::INDEPENDENTUV;
  pCaps->MaxTextureWidth = profile.maxTextureSize;
  pCaps->MaxTextureHeight = profile.maxTextureSize;
  pCaps->MaxVolumeExtent = 0;
  pCaps->MaxTextureRepeat = 8192;
  pCaps->MaxTextureAspectRatio = 2048;
  // Same as DXVK/Windows drivers. NFSU2 derives its world-texture filtering
  // from this value: with MaxAnisotropy = 1 it explicitly selects POINT min/mag
  // filtering (blocky roads).
  pCaps->MaxAnisotropy = profile.maxAnisotropy;
  pCaps->MaxVertexW = 1e10f;
  pCaps->GuardBandLeft = -8192.0f;
  pCaps->GuardBandTop = -8192.0f;
  pCaps->GuardBandRight = 8192.0f;
  pCaps->GuardBandBottom = 8192.0f;
  pCaps->StencilCaps = 0xFF | keys::stencilCaps::TWOSIDED;
  pCaps->FVFCaps = 8;
  pCaps->TextureOpCaps = 0x03FFFFFF & ~(keys::operationCaps::BUMPENVMAP |
                                        keys::operationCaps::BUMPENVMAPLUMINANCE);
  pCaps->MaxTextureBlendStages = 8;
  pCaps->MaxSimultaneousTextures = 8;
  pCaps->VertexProcessingCaps = keys::vertexCaps::TEXGEN |
                                keys::vertexCaps::DIRECTIONALLIGHTS |
                                keys::vertexCaps::LOCALVIEWER;
  pCaps->MaxActiveLights = 8;
  pCaps->MaxUserClipPlanes = 0;
  pCaps->MaxVertexBlendMatrices = 0;
  pCaps->MaxPrimitiveCount = 0xFFFFF;
  pCaps->MaxVertexIndex = 0xFFFFFF;
  pCaps->MaxStreams = 16;
  pCaps->MaxStreamStride = 256;
  pCaps->VertexShaderVersion = 0xfffe0300u;
  pCaps->MaxVertexShaderConst = 256;
  pCaps->PixelShaderVersion = 0xffff0300u;
  pCaps->PixelShader1xMaxValue = 8.0f;
  pCaps->DeclTypes = keys::declarationCaps::UBYTE4 | keys::declarationCaps::UBYTE4N | keys::declarationCaps::SHORT2N |
                     keys::declarationCaps::SHORT4N | keys::declarationCaps::USHORT2N |
                     keys::declarationCaps::USHORT4N;
  pCaps->NumSimultaneousRTs = 1;
  pCaps->MaxPointSize = 64.0f;
  return 0;
}

}
