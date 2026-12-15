#pragma once
#include "../render/material_state.h"
#include <algorithm>

namespace fo2guest {
// Apply only the intersection of each semantic and a validated partial
// upload. No dependency on which shader is currently bound.
inline void updateMaterial(fo2render::MaterialState& p,bool vertex,unsigned first,
                           const float* rows,unsigned count) {
    if (!rows || !count || first>=256 || count>256-first) return;
    auto put=[&](unsigned base,auto& dst) {
        static_assert(sizeof dst%16==0);
        const unsigned lo=std::max(base,first);
        const unsigned hi=std::min(base+unsigned(sizeof dst/16),first+count);
        if (lo<hi) std::memcpy(reinterpret_cast<unsigned char*>(&dst)+(lo-base)*16,
                               rows+(lo-first)*4,(hi-lo)*16);
    };
    if (!vertex) {
        put(0,p.visibility);
        put(1,p.light);
        put(7,p.filterWeight);
        return;
    }
    put(0,p.projectionMatrix);
    put(4,p.world);
    put(8,p.eye);
    put(14,p.waterTime);
    put(15,p.lightingScale);
    put(17,p.ambient);
    put(20,p.direction);
    put(21,p.sunlight);
    put(22,p.highlight);
    put(32,p.tint);
    put(32,p.taps);
    put(33,p.fresnel);
    put(33,p.skinProjection);
    put(37,p.bones);
    put(64,p.waves);
    put(66,p.waterEncoding);
    put(80,p.waterFrustum);
    put(95,p.intensity);
}
}
