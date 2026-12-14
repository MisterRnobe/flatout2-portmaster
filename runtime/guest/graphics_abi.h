#pragma once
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

constexpr uint32_t D3DBLENDOP_ADD=1;

constexpr uint32_t D3DBLEND_BLENDFACTOR=14;
constexpr uint32_t D3DBLEND_DESTALPHA=7;
constexpr uint32_t D3DBLEND_DESTCOLOR=9;
constexpr uint32_t D3DBLEND_INVBLENDFACTOR=15;
constexpr uint32_t D3DBLEND_INVDESTALPHA=8;
constexpr uint32_t D3DBLEND_INVDESTCOLOR=10;
constexpr uint32_t D3DBLEND_INVSRCALPHA=6;
constexpr uint32_t D3DBLEND_INVSRCCOLOR=4;
constexpr uint32_t D3DBLEND_ONE=2;
constexpr uint32_t D3DBLEND_SRCALPHA=5;
constexpr uint32_t D3DBLEND_SRCALPHASAT=11;
constexpr uint32_t D3DBLEND_SRCCOLOR=3;
constexpr uint32_t D3DBLEND_ZERO=1;

constexpr uint32_t D3DCAPS2_CANRENDERWINDOWED=0x00080000u;
constexpr uint32_t D3DCAPS2_FULLSCREENGAMMA=0x00020000u;

constexpr uint32_t D3DCLEAR_STENCIL=4;
constexpr uint32_t D3DCLEAR_TARGET=1;
constexpr uint32_t D3DCLEAR_ZBUFFER=2;

constexpr uint32_t D3DCMP_ALWAYS=8;
constexpr uint32_t D3DCMP_EQUAL=3;
constexpr uint32_t D3DCMP_LESSEQUAL=4;

constexpr uint32_t D3DCREATE_HARDWARE_VERTEXPROCESSING=64;

constexpr uint32_t D3DCUBEMAP_FACE_NEGATIVE_Z=5;

constexpr uint32_t D3DCULL_CCW=3;
constexpr uint32_t D3DCULL_CW=2;
constexpr uint32_t D3DCULL_NONE=1;

constexpr uint32_t D3DDECLTYPE_D3DCOLOR=4;
constexpr uint32_t D3DDECLTYPE_DEC3N=14;
constexpr uint32_t D3DDECLTYPE_FLOAT1=0;
constexpr uint32_t D3DDECLTYPE_FLOAT16_2=15;
constexpr uint32_t D3DDECLTYPE_FLOAT16_4=16;
constexpr uint32_t D3DDECLTYPE_FLOAT2=1;
constexpr uint32_t D3DDECLTYPE_FLOAT3=2;
constexpr uint32_t D3DDECLTYPE_FLOAT4=3;
constexpr uint32_t D3DDECLTYPE_UDEC3=13;

constexpr uint32_t D3DDECLUSAGE_COLOR=10;
constexpr uint32_t D3DDECLUSAGE_NORMAL=3;
constexpr uint32_t D3DDECLUSAGE_POSITION=0;
constexpr uint32_t D3DDECLUSAGE_POSITIONT=9;
constexpr uint32_t D3DDECLUSAGE_PSIZE=4;
constexpr uint32_t D3DDECLUSAGE_TEXCOORD=5;

constexpr uint32_t D3DDEVCAPS_CANRENDERAFTERFLIP=0x00000800u;
constexpr uint32_t D3DDEVCAPS_EXECUTESYSTEMMEMORY=16;
constexpr uint32_t D3DDEVCAPS_EXECUTEVIDEOMEMORY=32;
constexpr uint32_t D3DDEVCAPS_HWTRANSFORMANDLIGHT=0x00010000u;
constexpr uint32_t D3DDEVCAPS_TLVERTEXSYSTEMMEMORY=64;
constexpr uint32_t D3DDEVCAPS_TLVERTEXVIDEOMEMORY=128;

constexpr uint32_t D3DDEVTYPE_HAL=1;

constexpr uint32_t D3DDTCAPS_SHORT2N=4;
constexpr uint32_t D3DDTCAPS_SHORT4N=8;
constexpr uint32_t D3DDTCAPS_UBYTE4=1;
constexpr uint32_t D3DDTCAPS_UBYTE4N=2;
constexpr uint32_t D3DDTCAPS_USHORT2N=16;
constexpr uint32_t D3DDTCAPS_USHORT4N=32;

constexpr HRESULT D3DERR_DEVICELOST=int32_t(0x88760868u);
constexpr HRESULT D3DERR_DEVICENOTRESET=int32_t(0x88760869u);
constexpr HRESULT D3DERR_INVALIDCALL=int32_t(0x8876086cu);
constexpr HRESULT D3DERR_NOTAVAILABLE=int32_t(0x8876086au);
constexpr HRESULT D3DERR_NOTFOUND=int32_t(0x88760866u);

constexpr uint32_t D3DFILL_SOLID=3;

constexpr uint32_t D3DFMT_A16B16G16R16=36;
constexpr uint32_t D3DFMT_A16B16G16R16F=113;
constexpr uint32_t D3DFMT_A1R5G5B5=25;
constexpr uint32_t D3DFMT_A2B10G10R10=31;
constexpr uint32_t D3DFMT_A2R10G10B10=35;
constexpr uint32_t D3DFMT_A32B32G32R32F=116;
constexpr uint32_t D3DFMT_A4R4G4B4=26;
constexpr uint32_t D3DFMT_A8=28;
constexpr uint32_t D3DFMT_A8B8G8R8=32;
constexpr uint32_t D3DFMT_A8L8=51;
constexpr uint32_t D3DFMT_A8R8G8B8=21;
constexpr uint32_t D3DFMT_D16=80;
constexpr uint32_t D3DFMT_D24FS8=83;
constexpr uint32_t D3DFMT_D24S8=75;
constexpr uint32_t D3DFMT_D24X8=77;
constexpr uint32_t D3DFMT_D32=71;
constexpr uint32_t D3DFMT_DXT1=0x31545844u;
constexpr uint32_t D3DFMT_DXT2=0x32545844u;
constexpr uint32_t D3DFMT_DXT3=0x33545844u;
constexpr uint32_t D3DFMT_DXT4=0x34545844u;
constexpr uint32_t D3DFMT_DXT5=0x35545844u;
constexpr uint32_t D3DFMT_G16R16=34;
constexpr uint32_t D3DFMT_G16R16F=112;
constexpr uint32_t D3DFMT_G32R32F=115;
constexpr uint32_t D3DFMT_INDEX16=101;
constexpr uint32_t D3DFMT_INDEX32=102;
constexpr uint32_t D3DFMT_L16=81;
constexpr uint32_t D3DFMT_L8=50;
constexpr uint32_t D3DFMT_P8=41;
constexpr uint32_t D3DFMT_Q8W8V8U8=63;
constexpr uint32_t D3DFMT_R16F=111;
constexpr uint32_t D3DFMT_R32F=114;
constexpr uint32_t D3DFMT_R5G6B5=23;
constexpr uint32_t D3DFMT_R8G8B8=20;
constexpr uint32_t D3DFMT_UNKNOWN=0;
constexpr uint32_t D3DFMT_V16U16=64;
constexpr uint32_t D3DFMT_V8U8=60;
constexpr uint32_t D3DFMT_VERTEXDATA=100;
constexpr uint32_t D3DFMT_X1R5G5B5=24;
constexpr uint32_t D3DFMT_X4R4G4B4=30;
constexpr uint32_t D3DFMT_X8B8G8R8=33;
constexpr uint32_t D3DFMT_X8R8G8B8=22;

constexpr uint32_t D3DFVF_DIFFUSE=64;
constexpr uint32_t D3DFVF_NORMAL=16;
constexpr uint32_t D3DFVF_POSITION_MASK=0x0000400eu;
constexpr uint32_t D3DFVF_PSIZE=32;
constexpr uint32_t D3DFVF_SPECULAR=128;
constexpr uint32_t D3DFVF_TEX1=0x00000100u;
constexpr uint32_t D3DFVF_TEXCOUNT_MASK=0x00000f00u;
constexpr uint32_t D3DFVF_TEXCOUNT_SHIFT=8;
constexpr uint32_t D3DFVF_XYZ=2;
constexpr uint32_t D3DFVF_XYZRHW=4;

constexpr uint32_t D3DLOCK_DISCARD=0x00002000u;
constexpr uint32_t D3DLOCK_NOOVERWRITE=0x00001000u;
constexpr uint32_t D3DLOCK_READONLY=16;

constexpr uint32_t D3DMULTISAMPLE_NONE=0;

constexpr uint32_t D3DPMISCCAPS_BLENDOP=0x00000800u;
constexpr uint32_t D3DPMISCCAPS_COLORWRITEENABLE=128;
constexpr uint32_t D3DPMISCCAPS_CULLCCW=64;
constexpr uint32_t D3DPMISCCAPS_CULLCW=32;
constexpr uint32_t D3DPMISCCAPS_CULLNONE=16;

constexpr uint32_t D3DPOOL_DEFAULT=0;
constexpr uint32_t D3DPOOL_MANAGED=1;
constexpr uint32_t D3DPOOL_SYSTEMMEM=2;

constexpr uint32_t D3DPRASTERCAPS_DEPTHBIAS=0x04000000u;
constexpr uint32_t D3DPRASTERCAPS_FOGTABLE=0x00000100u;
constexpr uint32_t D3DPRASTERCAPS_FOGVERTEX=128;
constexpr uint32_t D3DPRASTERCAPS_MIPMAPLODBIAS=0x00002000u;
constexpr uint32_t D3DPRASTERCAPS_SCISSORTEST=0x01000000u;
constexpr uint32_t D3DPRASTERCAPS_SLOPESCALEDEPTHBIAS=0x02000000u;
constexpr uint32_t D3DPRASTERCAPS_ZTEST=16;

constexpr uint32_t D3DPRESENT_INTERVAL_IMMEDIATE=0x80000000u;
constexpr uint32_t D3DPRESENT_INTERVAL_ONE=1;

constexpr uint32_t D3DPSHADECAPS_ALPHAGOURAUDBLEND=0x00004000u;
constexpr uint32_t D3DPSHADECAPS_COLORGOURAUDRGB=8;
constexpr uint32_t D3DPSHADECAPS_FOGGOURAUD=0x00080000u;
constexpr uint32_t D3DPSHADECAPS_SPECULARGOURAUDRGB=0x00000200u;

constexpr uint32_t D3DPTADDRESSCAPS_CLAMP=4;
constexpr uint32_t D3DPTADDRESSCAPS_INDEPENDENTUV=16;
constexpr uint32_t D3DPTADDRESSCAPS_MIRROR=2;
constexpr uint32_t D3DPTADDRESSCAPS_WRAP=1;

constexpr uint32_t D3DPTEXTURECAPS_ALPHA=4;
constexpr uint32_t D3DPTEXTURECAPS_CUBEMAP=0x00000800u;
constexpr uint32_t D3DPTEXTURECAPS_MIPCUBEMAP=0x00010000u;
constexpr uint32_t D3DPTEXTURECAPS_MIPMAP=0x00004000u;
constexpr uint32_t D3DPTEXTURECAPS_NONPOW2CONDITIONAL=0x00000100u;
constexpr uint32_t D3DPTEXTURECAPS_PERSPECTIVE=1;
constexpr uint32_t D3DPTEXTURECAPS_POW2=2;
constexpr uint32_t D3DPTEXTURECAPS_PROJECTED=0x00000400u;

constexpr uint32_t D3DPTFILTERCAPS_MAGFANISOTROPIC=0x04000000u;
constexpr uint32_t D3DPTFILTERCAPS_MAGFLINEAR=0x02000000u;
constexpr uint32_t D3DPTFILTERCAPS_MAGFPOINT=0x01000000u;
constexpr uint32_t D3DPTFILTERCAPS_MINFANISOTROPIC=0x00000400u;
constexpr uint32_t D3DPTFILTERCAPS_MINFLINEAR=0x00000200u;
constexpr uint32_t D3DPTFILTERCAPS_MINFPOINT=0x00000100u;
constexpr uint32_t D3DPTFILTERCAPS_MIPFLINEAR=0x00020000u;
constexpr uint32_t D3DPTFILTERCAPS_MIPFPOINT=0x00010000u;

constexpr uint32_t D3DPT_TRIANGLELIST=4;
constexpr uint32_t D3DPT_TRIANGLESTRIP=5;

constexpr uint32_t D3DRS_ALPHABLENDENABLE=27;
constexpr uint32_t D3DRS_ALPHAFUNC=25;
constexpr uint32_t D3DRS_ALPHAREF=24;
constexpr uint32_t D3DRS_ALPHATESTENABLE=15;
constexpr uint32_t D3DRS_BLENDFACTOR=193;
constexpr uint32_t D3DRS_BLENDOP=171;
constexpr uint32_t D3DRS_BLENDOPALPHA=209;
constexpr uint32_t D3DRS_CCW_STENCILFAIL=186;
constexpr uint32_t D3DRS_CCW_STENCILFUNC=189;
constexpr uint32_t D3DRS_CCW_STENCILPASS=188;
constexpr uint32_t D3DRS_CCW_STENCILZFAIL=187;
constexpr uint32_t D3DRS_COLORWRITEENABLE=168;
constexpr uint32_t D3DRS_CULLMODE=22;
constexpr uint32_t D3DRS_DEPTHBIAS=195;
constexpr uint32_t D3DRS_DESTBLEND=20;
constexpr uint32_t D3DRS_DESTBLENDALPHA=208;
constexpr uint32_t D3DRS_FILLMODE=8;
constexpr uint32_t D3DRS_FOGCOLOR=34;
constexpr uint32_t D3DRS_FOGDENSITY=38;
constexpr uint32_t D3DRS_FOGENABLE=28;
constexpr uint32_t D3DRS_FOGEND=37;
constexpr uint32_t D3DRS_FOGSTART=36;
constexpr uint32_t D3DRS_FOGTABLEMODE=35;
constexpr uint32_t D3DRS_SCISSORTESTENABLE=174;
constexpr uint32_t D3DRS_SEPARATEALPHABLENDENABLE=206;
constexpr uint32_t D3DRS_SLOPESCALEDEPTHBIAS=175;
constexpr uint32_t D3DRS_SPECULARENABLE=29;
constexpr uint32_t D3DRS_SRCBLEND=19;
constexpr uint32_t D3DRS_SRCBLENDALPHA=207;
constexpr uint32_t D3DRS_SRGBWRITEENABLE=194;
constexpr uint32_t D3DRS_STENCILENABLE=52;
constexpr uint32_t D3DRS_STENCILFAIL=53;
constexpr uint32_t D3DRS_STENCILFUNC=56;
constexpr uint32_t D3DRS_STENCILMASK=58;
constexpr uint32_t D3DRS_STENCILPASS=55;
constexpr uint32_t D3DRS_STENCILREF=57;
constexpr uint32_t D3DRS_STENCILWRITEMASK=59;
constexpr uint32_t D3DRS_STENCILZFAIL=54;
constexpr uint32_t D3DRS_TEXTUREFACTOR=60;
constexpr uint32_t D3DRS_TWOSIDEDSTENCILMODE=185;
constexpr uint32_t D3DRS_ZENABLE=7;
constexpr uint32_t D3DRS_ZFUNC=23;
constexpr uint32_t D3DRS_ZWRITEENABLE=14;

constexpr uint32_t D3DRTYPE_CUBETEXTURE=5;
constexpr uint32_t D3DRTYPE_INDEXBUFFER=7;
constexpr uint32_t D3DRTYPE_SURFACE=1;
constexpr uint32_t D3DRTYPE_TEXTURE=3;
constexpr uint32_t D3DRTYPE_VERTEXBUFFER=6;
constexpr uint32_t D3DRTYPE_VOLUMETEXTURE=4;

constexpr uint32_t D3DSAMP_ADDRESSU=1;
constexpr uint32_t D3DSAMP_ADDRESSV=2;
constexpr uint32_t D3DSAMP_ADDRESSW=3;
constexpr uint32_t D3DSAMP_MAGFILTER=5;
constexpr uint32_t D3DSAMP_MAXANISOTROPY=10;
constexpr uint32_t D3DSAMP_MAXMIPLEVEL=9;
constexpr uint32_t D3DSAMP_MINFILTER=6;
constexpr uint32_t D3DSAMP_MIPFILTER=7;
constexpr uint32_t D3DSAMP_MIPMAPLODBIAS=8;
constexpr uint32_t D3DSAMP_SRGBTEXTURE=11;

constexpr uint32_t D3DSBT_ALL=1;
constexpr uint32_t D3DSBT_PIXELSTATE=2;
constexpr uint32_t D3DSBT_VERTEXSTATE=3;

constexpr uint32_t D3DSTENCILCAPS_TWOSIDED=0x00000100u;

constexpr uint32_t D3DSTENCILOP_INCRSAT=4;
constexpr uint32_t D3DSTENCILOP_KEEP=1;
constexpr uint32_t D3DSTENCILOP_REPLACE=3;

constexpr uint32_t D3DSTREAMSOURCE_INDEXEDDATA=0x40000000u;
constexpr uint32_t D3DSTREAMSOURCE_INSTANCEDATA=0x80000000u;

constexpr uint32_t D3DTADDRESS_CLAMP=3;
constexpr uint32_t D3DTADDRESS_WRAP=1;

constexpr uint32_t D3DTA_ALPHAREPLICATE=32;
constexpr uint32_t D3DTA_COMPLEMENT=16;
constexpr uint32_t D3DTA_CONSTANT=6;
constexpr uint32_t D3DTA_CURRENT=1;
constexpr uint32_t D3DTA_DIFFUSE=0;
constexpr uint32_t D3DTA_SELECTMASK=15;
constexpr uint32_t D3DTA_SPECULAR=4;
constexpr uint32_t D3DTA_TEMP=5;
constexpr uint32_t D3DTA_TEXTURE=2;
constexpr uint32_t D3DTA_TFACTOR=3;

constexpr uint32_t D3DTEXF_LINEAR=2;
constexpr uint32_t D3DTEXF_NONE=0;
constexpr uint32_t D3DTEXF_POINT=1;

constexpr uint32_t D3DTEXOPCAPS_BUMPENVMAP=0x00200000u;
constexpr uint32_t D3DTEXOPCAPS_BUMPENVMAPLUMINANCE=0x00400000u;

constexpr uint32_t D3DTOP_ADD=7;
constexpr uint32_t D3DTOP_ADDSIGNED=8;
constexpr uint32_t D3DTOP_ADDSIGNED2X=9;
constexpr uint32_t D3DTOP_ADDSMOOTH=11;
constexpr uint32_t D3DTOP_BLENDCURRENTALPHA=16;
constexpr uint32_t D3DTOP_BLENDDIFFUSEALPHA=12;
constexpr uint32_t D3DTOP_BLENDFACTORALPHA=14;
constexpr uint32_t D3DTOP_BLENDTEXTUREALPHA=13;
constexpr uint32_t D3DTOP_BLENDTEXTUREALPHAPM=15;
constexpr uint32_t D3DTOP_DISABLE=1;
constexpr uint32_t D3DTOP_DOTPRODUCT3=24;
constexpr uint32_t D3DTOP_LERP=26;
constexpr uint32_t D3DTOP_MODULATE=4;
constexpr uint32_t D3DTOP_MODULATE2X=5;
constexpr uint32_t D3DTOP_MODULATE4X=6;
constexpr uint32_t D3DTOP_MODULATEALPHA_ADDCOLOR=18;
constexpr uint32_t D3DTOP_MODULATECOLOR_ADDALPHA=19;
constexpr uint32_t D3DTOP_MODULATEINVALPHA_ADDCOLOR=20;
constexpr uint32_t D3DTOP_MODULATEINVCOLOR_ADDALPHA=21;
constexpr uint32_t D3DTOP_MULTIPLYADD=25;
constexpr uint32_t D3DTOP_PREMODULATE=17;
constexpr uint32_t D3DTOP_SELECTARG1=2;
constexpr uint32_t D3DTOP_SELECTARG2=3;
constexpr uint32_t D3DTOP_SUBTRACT=10;

constexpr uint32_t D3DTSS_ALPHAARG0=27;
constexpr uint32_t D3DTSS_ALPHAARG1=5;
constexpr uint32_t D3DTSS_ALPHAARG2=6;
constexpr uint32_t D3DTSS_ALPHAOP=4;
constexpr uint32_t D3DTSS_COLORARG0=26;
constexpr uint32_t D3DTSS_COLORARG1=2;
constexpr uint32_t D3DTSS_COLORARG2=3;
constexpr uint32_t D3DTSS_COLOROP=1;
constexpr uint32_t D3DTSS_CONSTANT=32;
constexpr uint32_t D3DTSS_RESULTARG=28;
constexpr uint32_t D3DTSS_TEXCOORDINDEX=11;
constexpr uint32_t D3DTSS_TEXTURETRANSFORMFLAGS=24;

constexpr uint32_t D3DTS_PROJECTION=3;
constexpr uint32_t D3DTS_TEXTURE0=16;
constexpr uint32_t D3DTS_VIEW=2;
constexpr uint32_t D3DTS_WORLD=0x00000100u;

constexpr uint32_t D3DTTFF_PROJECTED=0x00000100u;

constexpr uint32_t D3DUSAGE_DEPTHSTENCIL=2;
constexpr uint32_t D3DUSAGE_DYNAMIC=0x00000200u;
constexpr uint32_t D3DUSAGE_RENDERTARGET=1;

constexpr uint32_t D3DVTXPCAPS_DIRECTIONALLIGHTS=8;
constexpr uint32_t D3DVTXPCAPS_LOCALVIEWER=32;
constexpr uint32_t D3DVTXPCAPS_TEXGEN=1;

struct RECT { int32_t left,top,right,bottom; };
struct POINT { int32_t x,y; };
struct D3DRECT { int32_t x1,y1,x2,y2; };
struct D3DVIEWPORT9 { uint32_t X,Y,Width,Height; float MinZ,MaxZ; };
struct D3DMATRIX { float m[4][4]; };
struct D3DMATERIAL9 {
    struct Color { float r,g,b,a; } Diffuse,Ambient,Specular,Emissive;
    float Power;
};
struct D3DLIGHT9 { uint32_t words[26]; };
struct D3DVERTEXELEMENT9 { uint16_t Stream,Offset; uint8_t Type,Method,Usage,UsageIndex; };
constexpr D3DVERTEXELEMENT9 D3DDECL_END() { return {255,0,17,0,0,0}; }
struct D3DDISPLAYMODE { uint32_t Width,Height,RefreshRate,Format; };
struct D3DSURFACE_DESC {
    uint32_t Format,Type,Usage,Pool,MultiSampleType,MultiSampleQuality,Width,Height;
};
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
struct alignas(8) D3DADAPTER_IDENTIFIER9 {
    char Driver[512],Description[512],DeviceName[32];
    uint32_t reserved[2],VendorId,deviceInfo[7],WHQLLevel;
};

// The game reads these fields at fixed offsets. Preserve holes for
// capabilities the Metal backend does not advertise.
struct D3DCAPS9 {
    uint32_t DeviceType;
    uint32_t AdapterOrdinal;
    uint32_t reserved8[1];
    uint32_t Caps2;
    uint32_t reserved16[1];
    uint32_t PresentationIntervals;
    uint32_t reserved24[1];
    uint32_t DevCaps;
    uint32_t PrimitiveMiscCaps;
    uint32_t RasterCaps;
    uint32_t ZCmpCaps;
    uint32_t SrcBlendCaps;
    uint32_t DestBlendCaps;
    uint32_t AlphaCmpCaps;
    uint32_t ShadeCaps;
    uint32_t TextureCaps;
    uint32_t TextureFilterCaps;
    uint32_t CubeTextureFilterCaps;
    uint32_t reserved72[1];
    uint32_t TextureAddressCaps;
    uint32_t reserved80[2];
    uint32_t MaxTextureWidth;
    uint32_t MaxTextureHeight;
    uint32_t MaxVolumeExtent;
    uint32_t MaxTextureRepeat;
    uint32_t MaxTextureAspectRatio;
    uint32_t MaxAnisotropy;
    float MaxVertexW;
    float GuardBandLeft;
    float GuardBandTop;
    float GuardBandRight;
    float GuardBandBottom;
    uint32_t reserved132[1];
    uint32_t StencilCaps;
    uint32_t FVFCaps;
    uint32_t TextureOpCaps;
    uint32_t MaxTextureBlendStages;
    uint32_t MaxSimultaneousTextures;
    uint32_t VertexProcessingCaps;
    uint32_t MaxActiveLights;
    uint32_t MaxUserClipPlanes;
    uint32_t MaxVertexBlendMatrices;
    uint32_t reserved172[1];
    float MaxPointSize;
    uint32_t MaxPrimitiveCount;
    uint32_t MaxVertexIndex;
    uint32_t MaxStreams;
    uint32_t MaxStreamStride;
    uint32_t VertexShaderVersion;
    uint32_t MaxVertexShaderConst;
    uint32_t PixelShaderVersion;
    float PixelShader1xMaxValue;
    uint32_t reserved212[6];
    uint32_t DeclTypes;
    uint32_t NumSimultaneousRTs;
    uint32_t reserved244[15];
};
static_assert(sizeof(D3DCAPS9)==304 && alignof(D3DCAPS9)==4);
static_assert(sizeof(D3DADAPTER_IDENTIFIER9)==1104 && alignof(D3DADAPTER_IDENTIFIER9)==8);
static_assert(sizeof(D3DSURFACE_DESC)==32 && alignof(D3DSURFACE_DESC)==4);
static_assert(sizeof(D3DINDEXBUFFER_DESC)==20 && alignof(D3DINDEXBUFFER_DESC)==4);
static_assert(sizeof(D3DVERTEXBUFFER_DESC)==24 && alignof(D3DVERTEXBUFFER_DESC)==4);
static_assert(sizeof(D3DLOCKED_RECT)==16 && alignof(D3DLOCKED_RECT)==8);
static_assert(sizeof(D3DPRESENT_PARAMETERS)==64 && alignof(D3DPRESENT_PARAMETERS)==8);
static_assert(sizeof(D3DVIEWPORT9)==24 && alignof(D3DVIEWPORT9)==4);
static_assert(sizeof(D3DMATERIAL9)==68 && alignof(D3DMATERIAL9)==4);
static_assert(sizeof(D3DVERTEXELEMENT9)==8 && alignof(D3DVERTEXELEMENT9)==2);
static_assert(sizeof(D3DLIGHT9)==104 && alignof(D3DLIGHT9)==4);
static_assert(sizeof(D3DMATRIX)==64 && alignof(D3DMATRIX)==4);
static_assert(sizeof(D3DDISPLAYMODE)==16 && alignof(D3DDISPLAYMODE)==4);
static_assert(sizeof(RECT)==16 && alignof(RECT)==4);
static_assert(sizeof(POINT)==8 && alignof(POINT)==4);
} // namespace fo2guest::gfx
