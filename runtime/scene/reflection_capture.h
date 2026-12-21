#pragma once
#include "frame.h"
namespace fo2scene {
// Cube face axes in +X,-X,+Y,-Y,+Z,-Z order. Camera columns are
// screen right, screen up and forward, as in the direct scene vertex stage.
inline Matrix cubeCamera(unsigned face,const Matrix& camera) {
    constexpr Matrix axes[]={
        {0,0,-1,0, 0,1,0,0, 1,0,0,0},
        {0,0,1,0, 0,1,0,0, -1,0,0,0},
        {1,0,0,0, 0,0,-1,0, 0,1,0,0},
        {1,0,0,0, 0,0,1,0, 0,-1,0,0},
        {1,0,0,0, 0,1,0,0, 0,0,1,0},
        {-1,0,0,0, 0,1,0,0, 0,0,-1,0}
    };
    Matrix result=axes[face%6];
    for(unsigned i=12;i<15;i++) result[i]=camera[i];
    result[15]=1;
    return result;
}
// The 90 degree cube frustum is axis-aligned. Use the farthest corner
// on the face axis so a box straddling a seam survives on both faces.
inline bool cubeVisible(unsigned face,const Matrix& camera,const float* lo,const float* hi) {
    unsigned axis=(face%6)/2;
    float far=(face&1) ? camera[12+axis]-lo[axis] : hi[axis]-camera[12+axis];
    if (far<.35f) return false;
    for (unsigned i=0;i<3;i++) if (i!=axis &&
        (lo[i]-camera[12+i]>far || camera[12+i]-hi[i]>far)) return false;
    return true;
}
constexpr Matrix cubeProjection{1,0,0,0, 0,1,0,0, 0,0,1,1, 0,0,-.35f,0};
}
