#pragma once
#include "display_records.h"
#include "input_records.h"
#include "display_flags.h"
#include "state_keys.h"
#include "pixel_keys.h"
#include <cstddef>
#include <cstdint>

// Numeric keys and data layouts used by the lifted 32-bit game. No host
// graphics SDK, function tables or platform headers are required.
namespace fo2guest::gfx {
using HRESULT=int32_t;
using DWORD=uint32_t;
using UINT=uint32_t;
using ULONG=uint32_t;
using WORD=uint16_t;
using BYTE=uint8_t;
using LONG=int32_t;
using INT=int32_t;
using WINBOOL=int32_t;
using HWND=void*;
using HANDLE=void*;
using HMONITOR=void*;
constexpr HRESULT D3D_OK=0, E_POINTER=int32_t(0x80004003u);
constexpr bool FAILED(HRESULT value) { return value<0; }
constexpr bool SUCCEEDED(HRESULT value) { return value>=0; }

using D3DCOLOR=uint32_t;
using D3DDEVTYPE=uint32_t;
using D3DFORMAT=uint32_t;
using D3DPOOL=uint32_t;
using D3DPRIMITIVETYPE=uint32_t;
using D3DRENDERSTATETYPE=uint32_t;
using D3DRESOURCETYPE=uint32_t;
using D3DSAMPLERSTATETYPE=uint32_t;
using D3DSTATEBLOCKTYPE=uint32_t;
using D3DSWAPEFFECT=uint32_t;
using D3DTEXTUREFILTERTYPE=uint32_t;
using D3DTEXTURESTAGESTATETYPE=uint32_t;
using D3DTRANSFORMSTATETYPE=uint32_t;
using D3DBACKBUFFER_TYPE=uint32_t;
using D3DCUBEMAP_FACES=uint32_t;
using D3DMULTISAMPLE_TYPE=uint32_t;

constexpr uint32_t D3DBACKBUFFER_TYPE_MONO=0;

constexpr uint32_t D3DBLENDOP_ADD=keys::blendOp::ADD;

constexpr uint32_t D3DBLEND_BLENDFACTOR=keys::blend::BLENDFACTOR;
constexpr uint32_t D3DBLEND_DESTALPHA=keys::blend::DESTALPHA;
constexpr uint32_t D3DBLEND_DESTCOLOR=keys::blend::DESTCOLOR;
constexpr uint32_t D3DBLEND_INVBLENDFACTOR=keys::blend::INVBLENDFACTOR;
constexpr uint32_t D3DBLEND_INVDESTALPHA=keys::blend::INVDESTALPHA;
constexpr uint32_t D3DBLEND_INVDESTCOLOR=keys::blend::INVDESTCOLOR;
constexpr uint32_t D3DBLEND_INVSRCALPHA=keys::blend::INVSRCALPHA;
constexpr uint32_t D3DBLEND_INVSRCCOLOR=keys::blend::INVSRCCOLOR;
constexpr uint32_t D3DBLEND_ONE=keys::blend::ONE;
constexpr uint32_t D3DBLEND_SRCALPHA=keys::blend::SRCALPHA;
constexpr uint32_t D3DBLEND_SRCALPHASAT=keys::blend::SRCALPHASAT;
constexpr uint32_t D3DBLEND_SRCCOLOR=keys::blend::SRCCOLOR;
constexpr uint32_t D3DBLEND_ZERO=keys::blend::ZERO;

constexpr uint32_t D3DCAPS2_CANRENDERWINDOWED=keys::displayCaps::CANRENDERWINDOWED;
constexpr uint32_t D3DCAPS2_FULLSCREENGAMMA=keys::displayCaps::FULLSCREENGAMMA;

constexpr uint32_t D3DCLEAR_STENCIL=4;
constexpr uint32_t D3DCLEAR_TARGET=1;
constexpr uint32_t D3DCLEAR_ZBUFFER=2;

constexpr uint32_t D3DCMP_ALWAYS=keys::compare::ALWAYS;
constexpr uint32_t D3DCMP_EQUAL=3;
constexpr uint32_t D3DCMP_LESSEQUAL=keys::compare::LESSEQUAL;

constexpr uint32_t D3DCREATE_HARDWARE_VERTEXPROCESSING=64;

constexpr uint32_t D3DCUBEMAP_FACE_NEGATIVE_Z=5;

constexpr uint32_t D3DCULL_CCW=keys::cull::CCW;
constexpr uint32_t D3DCULL_CW=keys::cull::CW;
constexpr uint32_t D3DCULL_NONE=1;

constexpr uint32_t D3DDECLTYPE_D3DCOLOR=4;
constexpr uint32_t D3DDECLTYPE_DEC3N=keys::element::DEC3N;
constexpr uint32_t D3DDECLTYPE_FLOAT1=0;
constexpr uint32_t D3DDECLTYPE_FLOAT16_2=keys::element::FLOAT16_2;
constexpr uint32_t D3DDECLTYPE_FLOAT16_4=keys::element::FLOAT16_4;
constexpr uint32_t D3DDECLTYPE_FLOAT2=1;
constexpr uint32_t D3DDECLTYPE_FLOAT3=2;
constexpr uint32_t D3DDECLTYPE_FLOAT4=3;
constexpr uint32_t D3DDECLTYPE_UDEC3=keys::element::UDEC3;

constexpr uint32_t D3DDECLUSAGE_COLOR=keys::semantic::COLOR;
constexpr uint32_t D3DDECLUSAGE_NORMAL=keys::semantic::NORMAL;
constexpr uint32_t D3DDECLUSAGE_POSITION=keys::semantic::POSITION;
constexpr uint32_t D3DDECLUSAGE_POSITIONT=keys::semantic::POSITIONT;
constexpr uint32_t D3DDECLUSAGE_PSIZE=keys::semantic::PSIZE;
constexpr uint32_t D3DDECLUSAGE_TEXCOORD=keys::semantic::TEXCOORD;

constexpr uint32_t D3DDEVCAPS_CANRENDERAFTERFLIP=keys::deviceCaps::CANRENDERAFTERFLIP;
constexpr uint32_t D3DDEVCAPS_EXECUTESYSTEMMEMORY=keys::deviceCaps::EXECUTESYSTEMMEMORY;
constexpr uint32_t D3DDEVCAPS_EXECUTEVIDEOMEMORY=keys::deviceCaps::EXECUTEVIDEOMEMORY;
constexpr uint32_t D3DDEVCAPS_HWTRANSFORMANDLIGHT=keys::deviceCaps::HWTRANSFORMANDLIGHT;
constexpr uint32_t D3DDEVCAPS_TLVERTEXSYSTEMMEMORY=keys::deviceCaps::TLVERTEXSYSTEMMEMORY;
constexpr uint32_t D3DDEVCAPS_TLVERTEXVIDEOMEMORY=keys::deviceCaps::TLVERTEXVIDEOMEMORY;

constexpr uint32_t D3DDEVTYPE_HAL=1;

constexpr uint32_t D3DDTCAPS_SHORT2N=keys::declarationCaps::SHORT2N;
constexpr uint32_t D3DDTCAPS_SHORT4N=keys::declarationCaps::SHORT4N;
constexpr uint32_t D3DDTCAPS_UBYTE4=keys::declarationCaps::UBYTE4;
constexpr uint32_t D3DDTCAPS_UBYTE4N=keys::declarationCaps::UBYTE4N;
constexpr uint32_t D3DDTCAPS_USHORT2N=keys::declarationCaps::USHORT2N;
constexpr uint32_t D3DDTCAPS_USHORT4N=keys::declarationCaps::USHORT4N;

constexpr HRESULT D3DERR_DEVICELOST=int32_t(0x88760868u);
constexpr HRESULT D3DERR_DEVICENOTRESET=int32_t(0x88760869u);
constexpr HRESULT D3DERR_INVALIDCALL=keys::status::INVALIDCALL;
constexpr HRESULT D3DERR_NOTAVAILABLE=keys::status::NOTAVAILABLE;
constexpr HRESULT D3DERR_NOTFOUND=keys::status::NOTFOUND;

constexpr uint32_t D3DFILL_SOLID=keys::fill::SOLID;

constexpr uint32_t D3DFMT_A16B16G16R16=keys::format::A16B16G16R16;
constexpr uint32_t D3DFMT_A16B16G16R16F=keys::format::A16B16G16R16F;
constexpr uint32_t D3DFMT_A1R5G5B5=keys::format::A1R5G5B5;
constexpr uint32_t D3DFMT_A2B10G10R10=keys::format::A2B10G10R10;
constexpr uint32_t D3DFMT_A2R10G10B10=keys::format::A2R10G10B10;
constexpr uint32_t D3DFMT_A32B32G32R32F=keys::format::A32B32G32R32F;
constexpr uint32_t D3DFMT_A4R4G4B4=keys::format::A4R4G4B4;
constexpr uint32_t D3DFMT_A8=keys::format::A8;
constexpr uint32_t D3DFMT_A8B8G8R8=keys::format::A8B8G8R8;
constexpr uint32_t D3DFMT_A8L8=keys::format::A8L8;
constexpr uint32_t D3DFMT_A8R8G8B8=keys::format::A8R8G8B8;
constexpr uint32_t D3DFMT_D16=keys::format::D16;
constexpr uint32_t D3DFMT_D24FS8=keys::format::D24FS8;
constexpr uint32_t D3DFMT_D24S8=keys::format::D24S8;
constexpr uint32_t D3DFMT_D24X8=keys::format::D24X8;
constexpr uint32_t D3DFMT_D32=keys::format::D32;
constexpr uint32_t D3DFMT_DXT1=keys::format::DXT1;
constexpr uint32_t D3DFMT_DXT2=keys::format::DXT2;
constexpr uint32_t D3DFMT_DXT3=keys::format::DXT3;
constexpr uint32_t D3DFMT_DXT4=keys::format::DXT4;
constexpr uint32_t D3DFMT_DXT5=keys::format::DXT5;
constexpr uint32_t D3DFMT_G16R16=keys::format::G16R16;
constexpr uint32_t D3DFMT_G16R16F=keys::format::G16R16F;
constexpr uint32_t D3DFMT_G32R32F=keys::format::G32R32F;
constexpr uint32_t D3DFMT_INDEX16=keys::format::INDEX16;
constexpr uint32_t D3DFMT_INDEX32=keys::format::INDEX32;
constexpr uint32_t D3DFMT_L16=keys::format::L16;
constexpr uint32_t D3DFMT_L8=keys::format::L8;
constexpr uint32_t D3DFMT_P8=keys::format::P8;
constexpr uint32_t D3DFMT_Q8W8V8U8=keys::format::Q8W8V8U8;
constexpr uint32_t D3DFMT_R16F=keys::format::R16F;
constexpr uint32_t D3DFMT_R32F=keys::format::R32F;
constexpr uint32_t D3DFMT_R5G6B5=keys::format::R5G6B5;
constexpr uint32_t D3DFMT_R8G8B8=keys::format::R8G8B8;
constexpr uint32_t D3DFMT_UNKNOWN=keys::format::UNKNOWN;
constexpr uint32_t D3DFMT_V16U16=keys::format::V16U16;
constexpr uint32_t D3DFMT_V8U8=keys::format::V8U8;
constexpr uint32_t D3DFMT_VERTEXDATA=100;
constexpr uint32_t D3DFMT_X1R5G5B5=keys::format::X1R5G5B5;
constexpr uint32_t D3DFMT_X4R4G4B4=keys::format::X4R4G4B4;
constexpr uint32_t D3DFMT_X8B8G8R8=keys::format::X8B8G8R8;
constexpr uint32_t D3DFMT_X8R8G8B8=keys::format::X8R8G8B8;

constexpr uint32_t D3DFVF_DIFFUSE=keys::vertex::DIFFUSE;
constexpr uint32_t D3DFVF_NORMAL=keys::vertex::NORMAL;
constexpr uint32_t D3DFVF_POSITION_MASK=keys::vertex::POSITION_MASK;
constexpr uint32_t D3DFVF_PSIZE=keys::vertex::PSIZE;
constexpr uint32_t D3DFVF_SPECULAR=keys::vertex::SPECULAR;
constexpr uint32_t D3DFVF_TEX1=0x00000100u;
constexpr uint32_t D3DFVF_TEXCOUNT_MASK=keys::vertex::TEXCOUNT_MASK;
constexpr uint32_t D3DFVF_TEXCOUNT_SHIFT=keys::vertex::TEXCOUNT_SHIFT;
constexpr uint32_t D3DFVF_XYZ=keys::vertex::XYZ;
constexpr uint32_t D3DFVF_XYZRHW=keys::vertex::XYZRHW;

constexpr uint32_t D3DLOCK_DISCARD=keys::lock::DISCARD;
constexpr uint32_t D3DLOCK_NOOVERWRITE=0x00001000u;
constexpr uint32_t D3DLOCK_READONLY=keys::lock::READONLY;

constexpr uint32_t D3DMULTISAMPLE_NONE=keys::samples::NONE;

constexpr uint32_t D3DPMISCCAPS_BLENDOP=keys::primitiveCaps::BLENDOP;
constexpr uint32_t D3DPMISCCAPS_COLORWRITEENABLE=keys::primitiveCaps::COLORWRITEENABLE;
constexpr uint32_t D3DPMISCCAPS_CULLCCW=keys::primitiveCaps::CULLCCW;
constexpr uint32_t D3DPMISCCAPS_CULLCW=keys::primitiveCaps::CULLCW;
constexpr uint32_t D3DPMISCCAPS_CULLNONE=keys::primitiveCaps::CULLNONE;

constexpr uint32_t D3DPOOL_DEFAULT=keys::pool::DEFAULT;
constexpr uint32_t D3DPOOL_MANAGED=1;
constexpr uint32_t D3DPOOL_SYSTEMMEM=keys::pool::SYSTEMMEM;

constexpr uint32_t D3DPRASTERCAPS_DEPTHBIAS=keys::rasterCaps::DEPTHBIAS;
constexpr uint32_t D3DPRASTERCAPS_FOGTABLE=keys::rasterCaps::FOGTABLE;
constexpr uint32_t D3DPRASTERCAPS_FOGVERTEX=keys::rasterCaps::FOGVERTEX;
constexpr uint32_t D3DPRASTERCAPS_MIPMAPLODBIAS=keys::rasterCaps::MIPMAPLODBIAS;
constexpr uint32_t D3DPRASTERCAPS_SCISSORTEST=keys::rasterCaps::SCISSORTEST;
constexpr uint32_t D3DPRASTERCAPS_SLOPESCALEDEPTHBIAS=keys::rasterCaps::SLOPESCALEDEPTHBIAS;
constexpr uint32_t D3DPRASTERCAPS_ZTEST=keys::rasterCaps::ZTEST;

constexpr uint32_t D3DPRESENT_INTERVAL_IMMEDIATE=keys::present::INTERVAL_IMMEDIATE;
constexpr uint32_t D3DPRESENT_INTERVAL_ONE=keys::present::INTERVAL_ONE;

constexpr uint32_t D3DPSHADECAPS_ALPHAGOURAUDBLEND=keys::shadeCaps::ALPHAGOURAUDBLEND;
constexpr uint32_t D3DPSHADECAPS_COLORGOURAUDRGB=keys::shadeCaps::COLORGOURAUDRGB;
constexpr uint32_t D3DPSHADECAPS_FOGGOURAUD=keys::shadeCaps::FOGGOURAUD;
constexpr uint32_t D3DPSHADECAPS_SPECULARGOURAUDRGB=keys::shadeCaps::SPECULARGOURAUDRGB;

constexpr uint32_t D3DPTADDRESSCAPS_CLAMP=keys::addressCaps::CLAMP;
constexpr uint32_t D3DPTADDRESSCAPS_INDEPENDENTUV=keys::addressCaps::INDEPENDENTUV;
constexpr uint32_t D3DPTADDRESSCAPS_MIRROR=keys::addressCaps::MIRROR;
constexpr uint32_t D3DPTADDRESSCAPS_WRAP=keys::addressCaps::WRAP;

constexpr uint32_t D3DPTEXTURECAPS_ALPHA=keys::textureCaps::ALPHA;
constexpr uint32_t D3DPTEXTURECAPS_CUBEMAP=keys::textureCaps::CUBEMAP;
constexpr uint32_t D3DPTEXTURECAPS_MIPCUBEMAP=keys::textureCaps::MIPCUBEMAP;
constexpr uint32_t D3DPTEXTURECAPS_MIPMAP=keys::textureCaps::MIPMAP;
constexpr uint32_t D3DPTEXTURECAPS_NONPOW2CONDITIONAL=keys::textureCaps::NONPOW2CONDITIONAL;
constexpr uint32_t D3DPTEXTURECAPS_PERSPECTIVE=keys::textureCaps::PERSPECTIVE;
constexpr uint32_t D3DPTEXTURECAPS_POW2=keys::textureCaps::POW2;
constexpr uint32_t D3DPTEXTURECAPS_PROJECTED=keys::textureCaps::PROJECTED;

constexpr uint32_t D3DPTFILTERCAPS_MAGFANISOTROPIC=keys::filterCaps::MAGFANISOTROPIC;
constexpr uint32_t D3DPTFILTERCAPS_MAGFLINEAR=keys::filterCaps::MAGFLINEAR;
constexpr uint32_t D3DPTFILTERCAPS_MAGFPOINT=keys::filterCaps::MAGFPOINT;
constexpr uint32_t D3DPTFILTERCAPS_MINFANISOTROPIC=keys::filterCaps::MINFANISOTROPIC;
constexpr uint32_t D3DPTFILTERCAPS_MINFLINEAR=keys::filterCaps::MINFLINEAR;
constexpr uint32_t D3DPTFILTERCAPS_MINFPOINT=keys::filterCaps::MINFPOINT;
constexpr uint32_t D3DPTFILTERCAPS_MIPFLINEAR=keys::filterCaps::MIPFLINEAR;
constexpr uint32_t D3DPTFILTERCAPS_MIPFPOINT=keys::filterCaps::MIPFPOINT;

constexpr uint32_t D3DPT_TRIANGLELIST=4;
constexpr uint32_t D3DPT_TRIANGLESTRIP=keys::primitive::TRIANGLESTRIP;

constexpr uint32_t D3DRS_ALPHABLENDENABLE=keys::raster::ALPHABLENDENABLE;
constexpr uint32_t D3DRS_ALPHAFUNC=keys::raster::ALPHAFUNC;
constexpr uint32_t D3DRS_ALPHAREF=keys::raster::ALPHAREF;
constexpr uint32_t D3DRS_ALPHATESTENABLE=keys::raster::ALPHATESTENABLE;
constexpr uint32_t D3DRS_BLENDFACTOR=keys::raster::BLENDFACTOR;
constexpr uint32_t D3DRS_BLENDOP=keys::raster::BLENDOP;
constexpr uint32_t D3DRS_BLENDOPALPHA=keys::raster::BLENDOPALPHA;
constexpr uint32_t D3DRS_CCW_STENCILFAIL=keys::raster::CCW_STENCILFAIL;
constexpr uint32_t D3DRS_CCW_STENCILFUNC=keys::raster::CCW_STENCILFUNC;
constexpr uint32_t D3DRS_CCW_STENCILPASS=keys::raster::CCW_STENCILPASS;
constexpr uint32_t D3DRS_CCW_STENCILZFAIL=keys::raster::CCW_STENCILZFAIL;
constexpr uint32_t D3DRS_COLORWRITEENABLE=keys::raster::COLORWRITEENABLE;
constexpr uint32_t D3DRS_CULLMODE=keys::raster::CULLMODE;
constexpr uint32_t D3DRS_DEPTHBIAS=keys::raster::DEPTHBIAS;
constexpr uint32_t D3DRS_DESTBLEND=keys::raster::DESTBLEND;
constexpr uint32_t D3DRS_DESTBLENDALPHA=keys::raster::DESTBLENDALPHA;
constexpr uint32_t D3DRS_FILLMODE=keys::raster::FILLMODE;
constexpr uint32_t D3DRS_FOGCOLOR=keys::raster::FOGCOLOR;
constexpr uint32_t D3DRS_FOGDENSITY=keys::raster::FOGDENSITY;
constexpr uint32_t D3DRS_FOGENABLE=keys::raster::FOGENABLE;
constexpr uint32_t D3DRS_FOGEND=keys::raster::FOGEND;
constexpr uint32_t D3DRS_FOGSTART=keys::raster::FOGSTART;
constexpr uint32_t D3DRS_FOGTABLEMODE=keys::raster::FOGTABLEMODE;
constexpr uint32_t D3DRS_SCISSORTESTENABLE=keys::raster::SCISSORTESTENABLE;
constexpr uint32_t D3DRS_SEPARATEALPHABLENDENABLE=keys::raster::SEPARATEALPHABLENDENABLE;
constexpr uint32_t D3DRS_SLOPESCALEDEPTHBIAS=keys::raster::SLOPESCALEDEPTHBIAS;
constexpr uint32_t D3DRS_SPECULARENABLE=keys::raster::SPECULARENABLE;
constexpr uint32_t D3DRS_SRCBLEND=keys::raster::SRCBLEND;
constexpr uint32_t D3DRS_SRCBLENDALPHA=keys::raster::SRCBLENDALPHA;
constexpr uint32_t D3DRS_SRGBWRITEENABLE=keys::raster::SRGBWRITEENABLE;
constexpr uint32_t D3DRS_STENCILENABLE=keys::raster::STENCILENABLE;
constexpr uint32_t D3DRS_STENCILFAIL=keys::raster::STENCILFAIL;
constexpr uint32_t D3DRS_STENCILFUNC=keys::raster::STENCILFUNC;
constexpr uint32_t D3DRS_STENCILMASK=keys::raster::STENCILMASK;
constexpr uint32_t D3DRS_STENCILPASS=keys::raster::STENCILPASS;
constexpr uint32_t D3DRS_STENCILREF=keys::raster::STENCILREF;
constexpr uint32_t D3DRS_STENCILWRITEMASK=keys::raster::STENCILWRITEMASK;
constexpr uint32_t D3DRS_STENCILZFAIL=keys::raster::STENCILZFAIL;
constexpr uint32_t D3DRS_TEXTUREFACTOR=keys::raster::TEXTUREFACTOR;
constexpr uint32_t D3DRS_TWOSIDEDSTENCILMODE=keys::raster::TWOSIDEDSTENCILMODE;
constexpr uint32_t D3DRS_ZENABLE=keys::raster::ZENABLE;
constexpr uint32_t D3DRS_ZFUNC=keys::raster::ZFUNC;
constexpr uint32_t D3DRS_ZWRITEENABLE=keys::raster::ZWRITEENABLE;

constexpr uint32_t D3DRTYPE_CUBETEXTURE=keys::resource::CUBETEXTURE;
constexpr uint32_t D3DRTYPE_INDEXBUFFER=7;
constexpr uint32_t D3DRTYPE_SURFACE=keys::resource::SURFACE;
constexpr uint32_t D3DRTYPE_TEXTURE=keys::resource::TEXTURE;
constexpr uint32_t D3DRTYPE_VERTEXBUFFER=6;
constexpr uint32_t D3DRTYPE_VOLUMETEXTURE=keys::resource::VOLUMETEXTURE;

constexpr uint32_t D3DSAMP_ADDRESSU=keys::sampler::ADDRESSU;
constexpr uint32_t D3DSAMP_ADDRESSV=keys::sampler::ADDRESSV;
constexpr uint32_t D3DSAMP_ADDRESSW=keys::sampler::ADDRESSW;
constexpr uint32_t D3DSAMP_MAGFILTER=keys::sampler::MAGFILTER;
constexpr uint32_t D3DSAMP_MAXANISOTROPY=keys::sampler::MAXANISOTROPY;
constexpr uint32_t D3DSAMP_MAXMIPLEVEL=keys::sampler::MAXMIPLEVEL;
constexpr uint32_t D3DSAMP_MINFILTER=keys::sampler::MINFILTER;
constexpr uint32_t D3DSAMP_MIPFILTER=keys::sampler::MIPFILTER;
constexpr uint32_t D3DSAMP_MIPMAPLODBIAS=keys::sampler::MIPMAPLODBIAS;
constexpr uint32_t D3DSAMP_SRGBTEXTURE=keys::sampler::SRGBTEXTURE;

constexpr uint32_t D3DSBT_ALL=keys::scope::ALL;
constexpr uint32_t D3DSBT_PIXELSTATE=keys::scope::PIXELSTATE;
constexpr uint32_t D3DSBT_VERTEXSTATE=keys::scope::VERTEXSTATE;

constexpr uint32_t D3DSTENCILCAPS_TWOSIDED=keys::stencilCaps::TWOSIDED;

constexpr uint32_t D3DSTENCILOP_INCRSAT=4;
constexpr uint32_t D3DSTENCILOP_KEEP=keys::stencilOp::KEEP;
constexpr uint32_t D3DSTENCILOP_REPLACE=3;

constexpr uint32_t D3DSTREAMSOURCE_INDEXEDDATA=keys::stream::INDEXEDDATA;
constexpr uint32_t D3DSTREAMSOURCE_INSTANCEDATA=keys::stream::INSTANCEDATA;

constexpr uint32_t D3DTADDRESS_CLAMP=3;
constexpr uint32_t D3DTADDRESS_WRAP=keys::address::WRAP;

constexpr uint32_t D3DTA_ALPHAREPLICATE=32;
constexpr uint32_t D3DTA_COMPLEMENT=16;
constexpr uint32_t D3DTA_CONSTANT=6;
constexpr uint32_t D3DTA_CURRENT=keys::argument::CURRENT;
constexpr uint32_t D3DTA_DIFFUSE=keys::argument::DIFFUSE;
constexpr uint32_t D3DTA_SELECTMASK=15;
constexpr uint32_t D3DTA_SPECULAR=4;
constexpr uint32_t D3DTA_TEMP=5;
constexpr uint32_t D3DTA_TEXTURE=keys::argument::TEXTURE;
constexpr uint32_t D3DTA_TFACTOR=3;

constexpr uint32_t D3DTEXF_LINEAR=keys::filter::LINEAR;
constexpr uint32_t D3DTEXF_NONE=keys::filter::NONE;
constexpr uint32_t D3DTEXF_POINT=keys::filter::POINT;

constexpr uint32_t D3DTEXOPCAPS_BUMPENVMAP=keys::operationCaps::BUMPENVMAP;
constexpr uint32_t D3DTEXOPCAPS_BUMPENVMAPLUMINANCE=keys::operationCaps::BUMPENVMAPLUMINANCE;

constexpr uint32_t D3DTOP_ADD=7;
constexpr uint32_t D3DTOP_ADDSIGNED=8;
constexpr uint32_t D3DTOP_ADDSIGNED2X=9;
constexpr uint32_t D3DTOP_ADDSMOOTH=11;
constexpr uint32_t D3DTOP_BLENDCURRENTALPHA=16;
constexpr uint32_t D3DTOP_BLENDDIFFUSEALPHA=12;
constexpr uint32_t D3DTOP_BLENDFACTORALPHA=14;
constexpr uint32_t D3DTOP_BLENDTEXTUREALPHA=13;
constexpr uint32_t D3DTOP_BLENDTEXTUREALPHAPM=15;
constexpr uint32_t D3DTOP_DISABLE=keys::operation::DISABLE;
constexpr uint32_t D3DTOP_DOTPRODUCT3=24;
constexpr uint32_t D3DTOP_LERP=26;
constexpr uint32_t D3DTOP_MODULATE=keys::operation::MODULATE;
constexpr uint32_t D3DTOP_MODULATE2X=5;
constexpr uint32_t D3DTOP_MODULATE4X=6;
constexpr uint32_t D3DTOP_MODULATEALPHA_ADDCOLOR=18;
constexpr uint32_t D3DTOP_MODULATECOLOR_ADDALPHA=19;
constexpr uint32_t D3DTOP_MODULATEINVALPHA_ADDCOLOR=20;
constexpr uint32_t D3DTOP_MODULATEINVCOLOR_ADDALPHA=21;
constexpr uint32_t D3DTOP_MULTIPLYADD=25;
constexpr uint32_t D3DTOP_PREMODULATE=17;
constexpr uint32_t D3DTOP_SELECTARG1=keys::operation::SELECTARG1;
constexpr uint32_t D3DTOP_SELECTARG2=3;
constexpr uint32_t D3DTOP_SUBTRACT=10;

constexpr uint32_t D3DTSS_ALPHAARG0=keys::stage::ALPHAARG0;
constexpr uint32_t D3DTSS_ALPHAARG1=keys::stage::ALPHAARG1;
constexpr uint32_t D3DTSS_ALPHAARG2=keys::stage::ALPHAARG2;
constexpr uint32_t D3DTSS_ALPHAOP=keys::stage::ALPHAOP;
constexpr uint32_t D3DTSS_COLORARG0=keys::stage::COLORARG0;
constexpr uint32_t D3DTSS_COLORARG1=keys::stage::COLORARG1;
constexpr uint32_t D3DTSS_COLORARG2=keys::stage::COLORARG2;
constexpr uint32_t D3DTSS_COLOROP=keys::stage::COLOROP;
constexpr uint32_t D3DTSS_CONSTANT=32;
constexpr uint32_t D3DTSS_RESULTARG=keys::stage::RESULTARG;
constexpr uint32_t D3DTSS_TEXCOORDINDEX=keys::stage::TEXCOORDINDEX;
constexpr uint32_t D3DTSS_TEXTURETRANSFORMFLAGS=24;

constexpr uint32_t D3DTS_PROJECTION=keys::transform::PROJECTION;
constexpr uint32_t D3DTS_TEXTURE0=keys::transform::TEXTURE0;
constexpr uint32_t D3DTS_VIEW=keys::transform::VIEW;
constexpr uint32_t D3DTS_WORLD=keys::transform::WORLD;

constexpr uint32_t D3DTTFF_PROJECTED=0x00000100u;

constexpr uint32_t D3DUSAGE_DEPTHSTENCIL=keys::usage::DEPTHSTENCIL;
constexpr uint32_t D3DUSAGE_DYNAMIC=keys::usage::DYNAMIC;
constexpr uint32_t D3DUSAGE_RENDERTARGET=keys::usage::RENDERTARGET;

constexpr uint32_t D3DVTXPCAPS_DIRECTIONALLIGHTS=keys::vertexCaps::DIRECTIONALLIGHTS;
constexpr uint32_t D3DVTXPCAPS_LOCALVIEWER=keys::vertexCaps::LOCALVIEWER;
constexpr uint32_t D3DVTXPCAPS_TEXGEN=keys::vertexCaps::TEXGEN;

using RECT=fo2guest::input::Region;
using POINT=fo2guest::input::Point;
struct D3DRECT { int32_t x1,y1,x2,y2; };
struct D3DVIEWPORT9 { uint32_t X,Y,Width,Height; float MinZ,MaxZ; };
struct D3DMATRIX { float m[4][4]; };
struct D3DMATERIAL9 {
    struct Color { float r,g,b,a; } Diffuse,Ambient,Specular,Emissive;
    float Power;
};
struct D3DLIGHT9 { uint32_t words[26]; };
using D3DVERTEXELEMENT9=fo2guest::input::VertexField;
constexpr D3DVERTEXELEMENT9 D3DDECL_END() { return {255,0,17,0,0,0}; }
using D3DDISPLAYMODE=fo2guest::display::Mode;
using D3DSURFACE_DESC=fo2guest::input::SurfaceRecord;
struct D3DINDEXBUFFER_DESC { uint32_t Format,Type,Usage,Pool,Size; };
struct D3DVERTEXBUFFER_DESC { uint32_t Format,Type,Usage,Pool,Size,FVF; };

// Host-only records. The bridge translates pointers at the guest boundary.
struct D3DLOCKED_RECT { int32_t Pitch; void* pBits; };
struct D3DPRESENT_PARAMETERS {
    uint32_t BackBufferWidth,BackBufferHeight,BackBufferFormat,BackBufferCount;
    uint32_t MultiSampleType,MultiSampleQuality,SwapEffect;
    void* hDeviceWindow;
    int32_t Windowed,EnableAutoDepthStencil;
    uint32_t AutoDepthStencilFormat,Flags,FullScreen_RefreshRateInHz,PresentationInterval;
};
struct D3DDEVICE_CREATION_PARAMETERS {
    uint32_t AdapterOrdinal,DeviceType;
    void* hFocusWindow;
    uint32_t BehaviorFlags;
};
using D3DADAPTER_IDENTIFIER9=fo2guest::display::Identity;
using D3DCAPS9=fo2guest::display::Capabilities;
static_assert(sizeof(D3DSURFACE_DESC)==32 && alignof(D3DSURFACE_DESC)==4);
static_assert(sizeof(D3DINDEXBUFFER_DESC)==20 && alignof(D3DINDEXBUFFER_DESC)==4);
static_assert(sizeof(D3DVERTEXBUFFER_DESC)==24 && alignof(D3DVERTEXBUFFER_DESC)==4);
// These host-side records contain native pointers.
static_assert(sizeof(void*)==4 || sizeof(void*)==8);
static_assert(sizeof(D3DLOCKED_RECT)==(sizeof(void*)==8 ? 16 : 8) && alignof(D3DLOCKED_RECT)==alignof(void*));
static_assert(offsetof(D3DLOCKED_RECT,pBits)==sizeof(void*));
static_assert(sizeof(D3DPRESENT_PARAMETERS)==(sizeof(void*)==8 ? 64 : 56) && alignof(D3DPRESENT_PARAMETERS)==alignof(void*));
static_assert(offsetof(D3DPRESENT_PARAMETERS,hDeviceWindow)==(sizeof(void*)==8 ? 32 : 28));
static_assert(sizeof(D3DVIEWPORT9)==24 && alignof(D3DVIEWPORT9)==4);
static_assert(sizeof(D3DMATERIAL9)==68 && alignof(D3DMATERIAL9)==4);
static_assert(sizeof(D3DVERTEXELEMENT9)==8 && alignof(D3DVERTEXELEMENT9)==2);
static_assert(sizeof(D3DLIGHT9)==104 && alignof(D3DLIGHT9)==4);
static_assert(sizeof(D3DMATRIX)==64 && alignof(D3DMATRIX)==4);
static_assert(sizeof(D3DDISPLAYMODE)==16 && alignof(D3DDISPLAYMODE)==4);
static_assert(sizeof(RECT)==16 && alignof(RECT)==4);
static_assert(sizeof(POINT)==8 && alignof(POINT)==4);
} // namespace fo2guest::gfx
