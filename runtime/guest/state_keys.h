#pragma once
#include <cstdint>

// Numeric inputs from lifted code. Preserve their values for exact readback.
namespace fo2guest::keys {
namespace blendOp {
constexpr uint32_t ADD=1;
}
namespace blend {
constexpr uint32_t BLENDFACTOR=14;
constexpr uint32_t DESTALPHA=7;
constexpr uint32_t DESTCOLOR=9;
constexpr uint32_t INVBLENDFACTOR=15;
constexpr uint32_t INVDESTALPHA=8;
constexpr uint32_t INVDESTCOLOR=10;
constexpr uint32_t INVSRCALPHA=6;
constexpr uint32_t INVSRCCOLOR=4;
constexpr uint32_t ONE=2;
constexpr uint32_t SRCALPHA=5;
constexpr uint32_t SRCALPHASAT=11;
constexpr uint32_t SRCCOLOR=3;
constexpr uint32_t ZERO=1;
}
namespace compare {
constexpr uint32_t ALWAYS=8;
constexpr uint32_t LESSEQUAL=4;
}
namespace cull {
constexpr uint32_t CCW=3;
constexpr uint32_t CW=2;
}
namespace fill {
constexpr uint32_t SOLID=3;
}
namespace vertex {
constexpr uint32_t DIFFUSE=64;
constexpr uint32_t NORMAL=16;
constexpr uint32_t POSITION_MASK=0x0000400eu;
constexpr uint32_t PSIZE=32;
constexpr uint32_t SPECULAR=128;
constexpr uint32_t TEXCOUNT_MASK=0x00000f00u;
constexpr uint32_t TEXCOUNT_SHIFT=8;
constexpr uint32_t XYZ=2;
constexpr uint32_t XYZRHW=4;
}
namespace raster {
constexpr uint32_t SPECULARENABLE=29;
constexpr uint32_t ALPHABLENDENABLE=27;
constexpr uint32_t ALPHAFUNC=25;
constexpr uint32_t ALPHAREF=24;
constexpr uint32_t ALPHATESTENABLE=15;
constexpr uint32_t BLENDFACTOR=193;
constexpr uint32_t BLENDOP=171;
constexpr uint32_t BLENDOPALPHA=209;
constexpr uint32_t CCW_STENCILFAIL=186;
constexpr uint32_t CCW_STENCILFUNC=189;
constexpr uint32_t CCW_STENCILPASS=188;
constexpr uint32_t CCW_STENCILZFAIL=187;
constexpr uint32_t COLORWRITEENABLE=168;
constexpr uint32_t CULLMODE=22;
constexpr uint32_t DEPTHBIAS=195;
constexpr uint32_t DESTBLEND=20;
constexpr uint32_t DESTBLENDALPHA=208;
constexpr uint32_t FILLMODE=8;
constexpr uint32_t FOGCOLOR=34;
constexpr uint32_t FOGDENSITY=38;
constexpr uint32_t FOGENABLE=28;
constexpr uint32_t FOGEND=37;
constexpr uint32_t FOGSTART=36;
constexpr uint32_t FOGTABLEMODE=35;
constexpr uint32_t SCISSORTESTENABLE=174;
constexpr uint32_t SEPARATEALPHABLENDENABLE=206;
constexpr uint32_t SLOPESCALEDEPTHBIAS=175;
constexpr uint32_t SRCBLEND=19;
constexpr uint32_t SRCBLENDALPHA=207;
constexpr uint32_t SRGBWRITEENABLE=194;
constexpr uint32_t STENCILENABLE=52;
constexpr uint32_t STENCILFAIL=53;
constexpr uint32_t STENCILFUNC=56;
constexpr uint32_t STENCILMASK=58;
constexpr uint32_t STENCILPASS=55;
constexpr uint32_t STENCILREF=57;
constexpr uint32_t STENCILWRITEMASK=59;
constexpr uint32_t STENCILZFAIL=54;
constexpr uint32_t TEXTUREFACTOR=60;
constexpr uint32_t TWOSIDEDSTENCILMODE=185;
constexpr uint32_t ZENABLE=7;
constexpr uint32_t ZFUNC=23;
constexpr uint32_t ZWRITEENABLE=14;
}
namespace sampler {
constexpr uint32_t ADDRESSU=1;
constexpr uint32_t ADDRESSV=2;
constexpr uint32_t ADDRESSW=3;
constexpr uint32_t MAGFILTER=5;
constexpr uint32_t MAXANISOTROPY=10;
constexpr uint32_t MAXMIPLEVEL=9;
constexpr uint32_t MINFILTER=6;
constexpr uint32_t MIPFILTER=7;
constexpr uint32_t MIPMAPLODBIAS=8;
constexpr uint32_t SRGBTEXTURE=11;
}
namespace stencilOp {
constexpr uint32_t KEEP=1;
}
namespace stream {
constexpr uint32_t INDEXEDDATA=0x40000000u;
constexpr uint32_t INSTANCEDATA=0x80000000u;
}
namespace address {
constexpr uint32_t WRAP=1;
}
namespace argument {
constexpr uint32_t DIFFUSE=0;
constexpr uint32_t CURRENT=1;
constexpr uint32_t TEXTURE=2;
}
namespace filter {
constexpr uint32_t LINEAR=2;
constexpr uint32_t NONE=0;
constexpr uint32_t POINT=1;
}
namespace operation {
constexpr uint32_t DISABLE=1;
constexpr uint32_t MODULATE=4;
constexpr uint32_t SELECTARG1=2;
}
namespace stage {
constexpr uint32_t ALPHAARG0=27;
constexpr uint32_t ALPHAARG1=5;
constexpr uint32_t ALPHAARG2=6;
constexpr uint32_t ALPHAOP=4;
constexpr uint32_t COLORARG0=26;
constexpr uint32_t COLORARG1=2;
constexpr uint32_t COLORARG2=3;
constexpr uint32_t COLOROP=1;
constexpr uint32_t RESULTARG=28;
constexpr uint32_t TEXCOORDINDEX=11;
}
namespace transform {
constexpr uint32_t TEXTURE0=16;
constexpr uint32_t PROJECTION=3;
constexpr uint32_t VIEW=2;
constexpr uint32_t WORLD=0x00000100u;
}
namespace element {
constexpr uint32_t DEC3N=14;
constexpr uint32_t FLOAT16_2=15;
constexpr uint32_t FLOAT16_4=16;
constexpr uint32_t UDEC3=13;
}
namespace semantic {
constexpr uint32_t COLOR=10;
constexpr uint32_t NORMAL=3;
constexpr uint32_t POSITION=0;
constexpr uint32_t POSITIONT=9;
constexpr uint32_t PSIZE=4;
constexpr uint32_t TEXCOORD=5;
}
namespace primitive {
constexpr uint32_t TRIANGLESTRIP=5;
}
namespace scope {
constexpr uint32_t ALL=1;
constexpr uint32_t PIXELSTATE=2;
constexpr uint32_t VERTEXSTATE=3;
}
}
