#pragma once
#include "frame.h"

namespace fo2scene {
// Each lane follows one corner, preserving the scalar accumulation order.
// Share the XY terms across both Z faces. No horizontal floating-point sums.
inline bool visibleBox4(const Bounds& b,const Matrix& c,const Matrix& p) {
    using F = float __attribute__((vector_size(16)));
    using I = int __attribute__((vector_size(16)));
    const F x=F{b.lo[0],b.hi[0],b.lo[0],b.hi[0]}-c[12];
    const F y=F{b.lo[1],b.lo[1],b.hi[1],b.hi[1]}-c[13];
    const F a=x*c[0]+y*c[1], d=x*c[4]+y*c[5], e=x*c[8]+y*c[9];
    auto mask=[&](float z) {
        z-=c[14];
        F u=a+z*c[2], v=d+z*c[6], t=(e+z*c[10])*p[11];
        auto clip=[&](int i) { return u*p[i]+v*p[i+4]+t*p[i+8]+p[i+12]; };
        F X=clip(0), Y=clip(1), Z=clip(2), W=clip(3);
        return ((X < -W)&1) | ((X > W)&2) | ((Y < -W)&4) |
               ((Y > W)&8) | ((Z < F{})&16) | ((Z > W)&32);
    };
    I both=mask(b.lo[2]) & mask(b.hi[2]);
    return !(both[0]&both[1]&both[2]&both[3]);
}
}
