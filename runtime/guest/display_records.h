#pragma once
#include <cstdint>

// Fixed-size output buffers for the lifted startup queries. These records
// contain no host pointers and are copied into potentially unaligned memory.
namespace fo2guest::display {
struct Mode { uint32_t Width,Height,RefreshRate,Format; };
struct alignas(8) Identity {
    char Driver[512],Description[512],DeviceName[32];
    uint32_t reserved[2],VendorId,deviceInfo[7],WHQLLevel;
};

// The game reads these fields at fixed offsets. Preserve holes for
// capabilities the Metal backend does not advertise.
struct Capabilities {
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
static_assert(sizeof(Capabilities)==304 && alignof(Capabilities)==4);
static_assert(sizeof(Identity)==1104 && alignof(Identity)==8);
static_assert(sizeof(Mode)==16);
}
