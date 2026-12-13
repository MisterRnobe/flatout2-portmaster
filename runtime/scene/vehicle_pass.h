#pragma once
#include <cstddef>
#include <cstdint>

namespace fo2scene {
enum class VehiclePass { None, Glass, Window, DriverMask, FadedPaint, ShadowMask, ShadowProjection };

inline bool vehicleStride(VehiclePass pass,unsigned stride) {
    using P=VehiclePass;
    switch (pass) {
        case P::ShadowMask: return stride==12;
        case P::ShadowProjection: return stride==24;
        case P::Glass: return stride==32;
        case P::DriverMask:
        case P::FadedPaint:
        case P::Window: return stride==36;
        case P::None: return false;
    }
    return false;
}

// Static windows can also write opaque depth without testing texture alpha.
inline bool windowState(bool depth,bool write,bool blend,bool test,bool sourceOver) {
    return depth && write && (blend ? test && sourceOver : !test);
}

// The mask fragment program is also used for unrelated solid-color draws.
// Match the pair and layout before checking its render target and state.
inline VehiclePass vehicleProgram(uint64_t vs,size_t vsBytes,uint64_t ps,size_t psBytes,unsigned stride) {
    if (stride==36 && vs==0x801cd3f32d67e8efull && vsBytes==192 &&
        ps==0x3db0c8705d775f5dull && psBytes==20) return VehiclePass::DriverMask;
    if (stride==36 && vs==0x9a37acc8fb764662ull && vsBytes==508 &&
        ps==0xab68ec1bcbff82bfull && psBytes==212) return VehiclePass::FadedPaint;
    if (stride==36 && vs==0x301fd29e4853a13cull && vsBytes==388 &&
        ps==0xb20adcd636eb7f43ull && psBytes==128) return VehiclePass::Window;
    if (stride==12 && vs==0x71a0542d9d8da11bull && vsBytes==48 &&
        ps==0x3db0c8705d775f5dull && psBytes==20) return VehiclePass::ShadowMask;
    if (stride==24 && vs==0x31995700a7ef67efull && vsBytes==124 &&
        ps==0x2d9a05cfae93c9f6ull && psBytes==116) return VehiclePass::ShadowProjection;
    if (stride==32 && vs==0x87fc13fe2e2379a1ull && vsBytes==364 &&
        ps==0x63b1785cf7f3ea6full && psBytes==84) return VehiclePass::Glass;
    return VehiclePass::None;
}
}
