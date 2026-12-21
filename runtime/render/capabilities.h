#pragma once
#include <algorithm>
#include <cstdint>

namespace fo2render {
// Report sampled 2D formats with both linear and sRGB views. No API handles
// or vendor family numbers cross the backend boundary.
enum class BlockFormat { BC1, BC2, BC3, ASTC4x4 };
// Engine policy ceilings. A backend must narrow these to the limits and
// formats it can actually provide before publishing a device.
enum class RenderProfile { ModernMetal, LegacyMetal, GLES2, Vulkan };
enum class DepthFormat { Unavailable, D16, D24S8, D32F, D32FS8 };
struct DepthSupport {
    bool d16=false, d24s8=false, d32f=false, d32fs8=false;

    // Prefer a depth-only attachment. Never discard a stencil requirement.
    constexpr DepthFormat select(bool stencil) const {
        if (!stencil && d32f) return DepthFormat::D32F;
        if (!stencil && d16) return DepthFormat::D16;
        if (d24s8) return DepthFormat::D24S8;
        if (d32fs8) return DepthFormat::D32FS8;
        return DepthFormat::Unavailable;
    }
};

enum class ShaderPath { Full, Reduced, Unsupported };
struct ShaderResources {
    uint32_t attributes, fragmentSamplers;
    uint64_t vertexConstantBytes, fragmentConstantBytes;

    constexpr bool fits(const ShaderResources& limit) const {
        return attributes<=limit.attributes && fragmentSamplers<=limit.fragmentSamplers &&
               vertexConstantBytes<=limit.vertexConstantBytes &&
               fragmentConstantBytes<=limit.fragmentConstantBytes;
    }
};

// Shared scratch allocation for scene, shadow and motion batches.
inline constexpr uint32_t instanceScratchBytes=4095;
struct RenderLimits {
    uint32_t textureDimension, textureBudgetBytes;
    DepthSupport depth;
    ShaderResources shader;
    uint32_t instanceDataBytes; // zero disables hardware batching

    // Intersect a target policy with probed limits. Missing features stay off.
    constexpr RenderLimits constrainedBy(const RenderLimits& available) const {
        return {std::min(textureDimension,available.textureDimension),
                std::min(textureBudgetBytes,available.textureBudgetBytes),
                {depth.d16 && available.depth.d16, depth.d24s8 && available.depth.d24s8,
                 depth.d32f && available.depth.d32f, depth.d32fs8 && available.depth.d32fs8},
                {std::min(shader.attributes,available.shader.attributes),
                 std::min(shader.fragmentSamplers,available.shader.fragmentSamplers),
                 std::min(shader.vertexConstantBytes,available.shader.vertexConstantBytes),
                 std::min(shader.fragmentConstantBytes,available.shader.fragmentConstantBytes)},
                std::min(instanceDataBytes,available.instanceDataBytes)};
    }
    constexpr bool fitsTexture(uint32_t width, uint32_t height) const {
        return width && height && width<=textureDimension && height<=textureDimension;
    }
    constexpr ShaderPath selectShader(ShaderResources full, ShaderResources reduced) const {
        return full.fits(shader) ? ShaderPath::Full :
               reduced.fits(shader) ? ShaderPath::Reduced : ShaderPath::Unsupported;
    }
    // A single draw uses the non-instanced shader when a batch cannot fit.
    constexpr uint32_t batchSize(uint64_t stride) const {
        return stride && stride<=instanceDataBytes ? uint32_t(instanceDataBytes/stride) : 1;
    }
};

constexpr RenderLimits profileLimits(RenderProfile profile) {
    constexpr DepthSupport metalDepth{false,false,true,true};
    switch (profile) {
    case RenderProfile::ModernMetal:
        return {16384,512u<<20,metalDepth,{16,16,65536,65536},instanceScratchBytes};
    case RenderProfile::LegacyMetal:
        return {8192,128u<<20,metalDepth,{16,16,16384,16384},instanceScratchBytes};
    case RenderProfile::GLES2:
        return {2048,64u<<20,{true,false,false,false},{8,8,128*16,16*16},0};
    case RenderProfile::Vulkan:
        return {4096,256u<<20,{true,true,true,true},{16,16,16384,16384},instanceScratchBytes};
    }
    return {};
}

struct DeviceCapabilities {
    bool bc123=false;
    bool astcLdr4x4=false;
    bool rayTracing=false; // API availability, not a performance guarantee
    bool unifiedMemory=false;
    uint64_t maxBufferBytes=0;
    RenderLimits limits{};

    constexpr bool fitsBuffer(uint64_t bytes) const {
        return bytes && bytes<=maxBufferBytes;
    }

    constexpr bool supports(BlockFormat format) const {
        switch (format) {
        case BlockFormat::BC1:
        case BlockFormat::BC2:
        case BlockFormat::BC3: return bc123;
        case BlockFormat::ASTC4x4: return astcLdr4x4;
        }
        return false;
    }
};

enum class TexturePath { RGBA, BC, ASTC4x4 };
struct TexturePolicy {
    bool bc123=false;
    bool astcLdr4x4=false;

    // Prefer original DXT blocks over a lossy transcode. An ASTC-capable
    // device still needs an actual cooked variant for this particular asset.
    constexpr TexturePath select(bool hasBC, bool hasASTC) const {
        if (hasBC && bc123) return TexturePath::BC;
        if (hasASTC && astcLdr4x4) return TexturePath::ASTC4x4;
        return TexturePath::RGBA;
    }
};

constexpr TexturePolicy texturePolicy(const DeviceCapabilities& caps, bool disableBC, bool needsPixels) {
    // CPU material inspection in the experimental reflection path needs RGBA.
    return {caps.bc123 && !disableBC && !needsPixels, caps.astcLdr4x4 && !needsPixels};
}
}
