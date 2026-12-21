#pragma once
#include <cstdint>

// Numeric inputs from lifted code. Preserve their values for exact readback.
namespace fo2guest::keys {
namespace format {
constexpr uint32_t A16B16G16R16=36;
constexpr uint32_t A16B16G16R16F=113;
constexpr uint32_t A2B10G10R10=31;
constexpr uint32_t A2R10G10B10=35;
constexpr uint32_t A32B32G32R32F=116;
constexpr uint32_t G16R16=34;
constexpr uint32_t G16R16F=112;
constexpr uint32_t G32R32F=115;
constexpr uint32_t INDEX16=101;
constexpr uint32_t INDEX32=102;
constexpr uint32_t L16=81;
constexpr uint32_t Q8W8V8U8=63;
constexpr uint32_t R16F=111;
constexpr uint32_t R32F=114;
constexpr uint32_t R8G8B8=20;
constexpr uint32_t V16U16=64;
constexpr uint32_t V8U8=60;
constexpr uint32_t A1R5G5B5=25;
constexpr uint32_t A4R4G4B4=26;
constexpr uint32_t A8=28;
constexpr uint32_t A8B8G8R8=32;
constexpr uint32_t A8L8=51;
constexpr uint32_t A8R8G8B8=21;
constexpr uint32_t D16=80;
constexpr uint32_t D24FS8=83;
constexpr uint32_t D24S8=75;
constexpr uint32_t D24X8=77;
constexpr uint32_t D32=71;
constexpr uint32_t DXT1=0x31545844u;
constexpr uint32_t DXT2=0x32545844u;
constexpr uint32_t DXT3=0x33545844u;
constexpr uint32_t DXT4=0x34545844u;
constexpr uint32_t DXT5=0x35545844u;
constexpr uint32_t L8=50;
constexpr uint32_t P8=41;
constexpr uint32_t R5G6B5=23;
constexpr uint32_t UNKNOWN=0;
constexpr uint32_t X1R5G5B5=24;
constexpr uint32_t X4R4G4B4=30;
constexpr uint32_t X8B8G8R8=33;
constexpr uint32_t X8R8G8B8=22;
}
namespace resource {
constexpr uint32_t CUBETEXTURE=5;
constexpr uint32_t SURFACE=1;
constexpr uint32_t TEXTURE=3;
constexpr uint32_t VOLUMETEXTURE=4;
}
namespace usage {
constexpr uint32_t DYNAMIC=0x00000200u;
constexpr uint32_t DEPTHSTENCIL=2;
constexpr uint32_t RENDERTARGET=1;
}
namespace pool {
constexpr uint32_t SYSTEMMEM=2;
constexpr uint32_t DEFAULT=0;
}
namespace status {
constexpr int32_t NOTFOUND=int32_t(0x88760866u);
constexpr int32_t INVALIDCALL=int32_t(0x8876086cu);
constexpr int32_t NOTAVAILABLE=int32_t(0x8876086au);
}
namespace samples {
constexpr uint32_t NONE=0;
}
namespace lock {
constexpr uint32_t DISCARD=0x00002000u;
constexpr uint32_t READONLY=16;
}
}
