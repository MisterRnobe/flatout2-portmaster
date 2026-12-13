#pragma once
#include <array>
#include "environment.h"

namespace fo2scene {
// World-space direction points toward the sun. RGB values include intensity.
// Keep the source separate from visibility so shadow passes can reuse it.
struct Lighting {
    std::array<float,3> toSun{}, sun{}, ambient{};
    bool valid=false;
    float ground=0; // Stable low elevation of the static track, in world units.
};
enum class VehiclePart { None, Tire, Windshield, ShearSpring, ScaleSpring, Driver };
inline bool isSpring(VehiclePart p) {
    return p==VehiclePart::ScaleSpring || p==VehiclePart::ShearSpring;
}
struct Surface {
    float roughness=.72f, metallic=0;
    bool layered=false;
    Environment environment=Environment::Unknown;
};
}
