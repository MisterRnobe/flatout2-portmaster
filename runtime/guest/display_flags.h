#pragma once
#include <cstdint>

// Numeric inputs from lifted code. Preserve their values for exact readback.
namespace fo2guest::keys {
namespace displayCaps {
constexpr uint32_t CANRENDERWINDOWED=0x00080000u;
constexpr uint32_t FULLSCREENGAMMA=0x00020000u;
}
namespace deviceCaps {
constexpr uint32_t CANRENDERAFTERFLIP=0x00000800u;
constexpr uint32_t EXECUTESYSTEMMEMORY=16;
constexpr uint32_t EXECUTEVIDEOMEMORY=32;
constexpr uint32_t HWTRANSFORMANDLIGHT=0x00010000u;
constexpr uint32_t TLVERTEXSYSTEMMEMORY=64;
constexpr uint32_t TLVERTEXVIDEOMEMORY=128;
}
namespace declarationCaps {
constexpr uint32_t SHORT2N=4;
constexpr uint32_t SHORT4N=8;
constexpr uint32_t UBYTE4=1;
constexpr uint32_t UBYTE4N=2;
constexpr uint32_t USHORT2N=16;
constexpr uint32_t USHORT4N=32;
}
namespace primitiveCaps {
constexpr uint32_t BLENDOP=0x00000800u;
constexpr uint32_t COLORWRITEENABLE=128;
constexpr uint32_t CULLCCW=64;
constexpr uint32_t CULLCW=32;
constexpr uint32_t CULLNONE=16;
}
namespace rasterCaps {
constexpr uint32_t DEPTHBIAS=0x04000000u;
constexpr uint32_t FOGTABLE=0x00000100u;
constexpr uint32_t FOGVERTEX=128;
constexpr uint32_t MIPMAPLODBIAS=0x00002000u;
constexpr uint32_t SCISSORTEST=0x01000000u;
constexpr uint32_t SLOPESCALEDEPTHBIAS=0x02000000u;
constexpr uint32_t ZTEST=16;
}
namespace present {
constexpr uint32_t INTERVAL_IMMEDIATE=0x80000000u;
constexpr uint32_t INTERVAL_ONE=1;
}
namespace shadeCaps {
constexpr uint32_t ALPHAGOURAUDBLEND=0x00004000u;
constexpr uint32_t COLORGOURAUDRGB=8;
constexpr uint32_t FOGGOURAUD=0x00080000u;
constexpr uint32_t SPECULARGOURAUDRGB=0x00000200u;
}
namespace addressCaps {
constexpr uint32_t CLAMP=4;
constexpr uint32_t INDEPENDENTUV=16;
constexpr uint32_t MIRROR=2;
constexpr uint32_t WRAP=1;
}
namespace textureCaps {
constexpr uint32_t ALPHA=4;
constexpr uint32_t CUBEMAP=0x00000800u;
constexpr uint32_t MIPCUBEMAP=0x00010000u;
constexpr uint32_t MIPMAP=0x00004000u;
constexpr uint32_t NONPOW2CONDITIONAL=0x00000100u;
constexpr uint32_t PERSPECTIVE=1;
constexpr uint32_t POW2=2;
constexpr uint32_t PROJECTED=0x00000400u;
}
namespace filterCaps {
constexpr uint32_t MAGFANISOTROPIC=0x04000000u;
constexpr uint32_t MAGFLINEAR=0x02000000u;
constexpr uint32_t MAGFPOINT=0x01000000u;
constexpr uint32_t MINFANISOTROPIC=0x00000400u;
constexpr uint32_t MINFLINEAR=0x00000200u;
constexpr uint32_t MINFPOINT=0x00000100u;
constexpr uint32_t MIPFLINEAR=0x00020000u;
constexpr uint32_t MIPFPOINT=0x00010000u;
}
namespace stencilCaps {
constexpr uint32_t TWOSIDED=0x00000100u;
}
namespace operationCaps {
constexpr uint32_t BUMPENVMAP=0x00200000u;
constexpr uint32_t BUMPENVMAPLUMINANCE=0x00400000u;
}
namespace vertexCaps {
constexpr uint32_t DIRECTIONALLIGHTS=8;
constexpr uint32_t LOCALVIEWER=32;
constexpr uint32_t TEXGEN=1;
}
}
