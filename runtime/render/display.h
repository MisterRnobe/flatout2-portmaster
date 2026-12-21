#pragma once
#include <cstdint>

namespace fo2render {
// Startup policy for the game's single logical display. This is available
// before opening a window or querying hardware compression capabilities.
struct DisplayProfile {
    uint32_t width, height, refreshHz;
    const char* driver;
    const char* description;
    const char* name;
    uint32_t vendor, maxTextureSize, maxAnisotropy;
    bool depth16, depth32, depth24, depth24Stencil8;

    constexpr uint32_t displayCount() const { return 1; }
    constexpr uint32_t modeCount() const { return 1; }
    // The logical backbuffer can be converted for presentation.
    constexpr bool supportsPresentation() const { return true; }
    constexpr bool supportsSamples(uint32_t samples) const { return samples==1; }
};

DisplayProfile backendDisplayProfile(uint32_t width, uint32_t height);
DisplayProfile displayProfile();
}
