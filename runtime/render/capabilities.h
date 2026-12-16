#pragma once
#include <cstdint>

namespace fo2render {
// Report sampled 2D formats with both linear and sRGB views. No API handles
// or vendor family numbers cross the backend boundary.
enum class BlockFormat { BC1, BC2, BC3, ASTC4x4 };
struct DeviceCapabilities {
    bool bc123=false;
    bool astcLdr4x4=false;
    bool rayTracing=false; // API availability, not a performance guarantee
    bool unifiedMemory=false;
    uint64_t maxBufferBytes=0;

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

constexpr TexturePolicy texturePolicy(DeviceCapabilities caps, bool disableBC, bool needsPixels) {
    // CPU material inspection in the experimental reflection path needs RGBA.
    return {caps.bc123 && !disableBC && !needsPixels, caps.astcLdr4x4 && !needsPixels};
}
}
