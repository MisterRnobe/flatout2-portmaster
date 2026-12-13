#pragma once
#include "frame.h"
#include "lighting.h"
#include <cmath>

namespace fo2scene {
constexpr unsigned shadowSize=1024;
constexpr float shadowSpan=32.f, farShadowSpan=128.f, shadowDepth=256.f;

// Column-major, Metal clip depth [0,1]. Snap the camera in light space
// so a stationary surface does not slide across the texel grid.
inline Matrix sunProjection(const Matrix& camera,const Lighting& light,float span=shadowSpan) {
    auto z=light.toSun;
    auto cross=[](auto a,auto b)->std::array<float,3> {
        return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
    };
    std::array<float,3> up{0,1,0};
    if (std::abs(z[1])>.98f) up={1,0,0};
    auto x=cross(up,z);
    float len=std::sqrt(x[0]*x[0]+x[1]*x[1]+x[2]*x[2]);
    for (auto& v:x) v/=len;
    auto y=cross(z,x);
    Matrix result=identity;
    for (unsigned i=0;i<3;++i) {
        result[i*4]=x[i]*2/span;
        result[i*4+1]=y[i]*2/span;
        result[i*4+2]=-z[i]/shadowDepth;
    }
    for (unsigned row=0;row<3;++row) {
        float offset=0;
        for (unsigned i=0;i<3;++i) offset-=camera[12+i]*result[i*4+row];
        result[12+row]=row==2 ? offset+.5f : std::round(offset*(shadowSize/2))/(shadowSize/2);
    }
    return result;
}
}
