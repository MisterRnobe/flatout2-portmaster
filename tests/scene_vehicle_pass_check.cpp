#include "../runtime/scene/vehicle_pass.h"
#include "../runtime/scene/material_batch.h"
#include <cassert>

int main() {
    using namespace fo2scene;
    using Pass=VehiclePass;
    assert(windowState(true,true,false,false,false));
    assert(windowState(true,true,true,true,true));
    assert(!windowState(true,true,true,true,false));
    assert(!windowState(true,true,false,true,true));
    assert(!windowState(true,true,true,false,true));
    assert(!windowState(true,false,false,false,false));
    assert(!windowState(false,true,false,false,false));
    assert(vehicleStride(Pass::ShadowMask,12));
    assert(!vehicleStride(Pass::ShadowMask,36));
    assert(vehicleStride(Pass::DriverMask,36));
    assert(!vehicleStride(Pass::DriverMask,12));
    assert(vehicleStride(Pass::ShadowProjection,24));
    assert(!vehicleStride(Pass::ShadowProjection,32));
    assert(vehicleStride(Pass::Glass,32));
    assert(!vehicleStride(Pass::Glass,36));
    assert(vehicleStride(Pass::Window,36));
    assert(!vehicleStride(Pass::Window,32));
    assert(!vehicleStride(Pass::None,0));
    assert(vehicleProgram(0x301fd29e4853a13cull,388,0xb20adcd636eb7f43ull,128,36)==Pass::Window);
    assert(vehicleProgram(0x301fd29e4853a13cull,388,0xb20adcd636eb7f43ull,128,32)==Pass::None);
    constexpr uint64_t solid=0x3db0c8705d775f5dull;
    assert(vehicleProgram(0x71a0542d9d8da11bull,48,solid,20,12)==Pass::ShadowMask);
    assert(vehicleProgram(0x31995700a7ef67efull,124,0x2d9a05cfae93c9f6ull,116,24)==Pass::ShadowProjection);
    assert(vehicleProgram(0x87fc13fe2e2379a1ull,364,0x63b1785cf7f3ea6full,84,32)==Pass::Glass);
    assert(vehicleProgram(0x71a0542d9d8da11bull,48,solid,20,24)==Pass::None);
    assert(vehicleProgram(0x71a0542d9d8da11bull,48,solid,24,12)==Pass::None);
    assert(vehicleProgram(0x31995700a7ef67efull,124,solid,20,24)==Pass::None);
    MaterialRoutes shadows{false,false,false,true},glass{false,false,true,false},legacy{true,true,false,false};
    assert(shadows.accepts(12) && shadows.accepts(24) && !shadows.accepts(32));
    assert(glass.accepts(36) && legacy.accepts(36) && shadows.accepts(36));
    assert(vehicleProgram(0x801cd3f32d67e8efull,192,solid,20,36)==Pass::DriverMask);
    assert(vehicleProgram(0x801cd3f32d67e8efull,192,solid,20,32)==Pass::None);
    assert(vehicleProgram(0x9a37acc8fb764662ull,508,0xab68ec1bcbff82bfull,212,36)==Pass::FadedPaint);
    assert(!glass.accepts(12) && !glass.accepts(24) && glass.accepts(32));
    assert(!legacy.accepts(12) && legacy.accepts(24) && legacy.accepts(32));
}
