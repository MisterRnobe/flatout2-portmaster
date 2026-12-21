#pragma once
#include "frame.h"
#include "lighting.h"
#include <cmath>
#include <algorithm>

namespace fo2scene {
// Unnormalized world ray = center + ndc.x * right + ndc.y * up.
// Invert the perspective convention used by nativeVS, excluding translation.
struct alignas(16) SkyView {
    std::array<float,4> center{},right{},up{},sun{},radiance{},air{},horizon{};
};
static_assert(sizeof(SkyView)==112);
inline SkyView skyView(const Matrix& camera,const Matrix& p,const Lighting& light,float density=1.f) {
    SkyView s{};
    if (!light.valid || !(std::abs(p[0])>.001f && std::abs(p[5])>.001f &&
        std::abs(std::abs(p[11])-1)<.001f && p[15]==0)) return {};
    for (unsigned i=0;i<3;i++) {
        s.right[i]=camera[i]/p[0];
        s.up[i]=camera[4+i]/p[5];
        s.center[i]=camera[8+i]-(p[8]*s.right[i]+p[9]*s.up[i])/p[11];
        if (!std::isfinite(s.center[i])) return {};
        s.sun[i]=light.toSun[i];
        s.radiance[i]=light.sun[i];
    }
    s.sun[3]=1;
    // The camera and the haze reference share a world-space vertical axis.
    // Normalize by the 24 m scale height before the shader integrates density.
    float height=camera[13]-light.ground;
    if (std::isfinite(height) && density>0 && density<=4 && std::abs(p[14])>1e-5f) {
        constexpr float scale=1.f/24.f;
        s.air={height*scale,scale,density*.00064f,density*.00185f};
        for (unsigned i=0;i<3;i++) {
            float tint=.21f+.045f*i;
            s.horizon[i]=tint*(.42f+std::min(light.ambient[i],1.f))+.085f*std::min(light.sun[i],2.f);
        }
    }
    return s;
}
}
