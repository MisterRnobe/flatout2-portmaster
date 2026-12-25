#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

// Six vertices selected from sixteen templates, each with a position,
// a normal and a UV pair. The lift stores both matrix products as float.
typedef struct { float xyz[3]; uint32_t color; float uv[2]; } Fo2EffectVertex;
typedef struct { Fo2EffectVertex vertices[6]; uint32_t blue; } Fo2Effect6;
_Static_assert(sizeof(Fo2EffectVertex)==24,"Unexpected effect vertex layout");

static inline float fo2EffectFloat(uint32_t address) {
    float f;
    memcpy(&f,(const void*)ADDR(address),4);
    return f;
}

static inline double fo2EffectDouble(uint32_t address) {
    double d;
    memcpy(&d,(const void*)ADDR(address),8);
    return d;
}

static inline int fo2EffectInteger(double value,uint16_t cw,uint32_t* out) {
    if (!(value>=-0x1p63 && value<0x1p63)) return 0;
    *out=(uint32_t)fp_st0_to_i64(value,0,cw);
    return 1;
}

// args points to the first stack argument, immediately after the return PC.
static inline int fo2BuildEffect6(Fo2Effect6* out,uint32_t args,uint32_t atlas,uint16_t cw) {
    const double scale=fo2EffectFloat(args+16);
    const double phase=fo2EffectFloat(args+8);
    const double period=fo2EffectDouble(0x67de28), halfTurn=fo2EffectDouble(0x67de18);
    uint32_t index;
    if (!isfinite(phase) || !(period>0 && halfTurn>0) ||
        !fo2EffectInteger(scale*fo2EffectFloat(0x67de08),cw,&index)) return 0;
    const float ax=fmod(scale*fo2EffectFloat(0x67de30),period)*phase+
                   fmod(scale*fo2EffectFloat(0x67de20),halfTurn);
    const float ay=fmod(scale*fo2EffectFloat(0x67de10),period)*phase+
                   fmod(scale*fo2EffectFloat(0x67de0c),halfTurn);
    if (!isfinite(ax) || !isfinite(ay)) return 0;
    const float sx=sin(ax),cx=cos(ax),sy=sin(ay),cy=cos(ay);
    // Rx * Ry, then uniform scale. Keep the two rounding boundaries.
    const float r[9]={cy,0,-sy, (double)sx*sy,cx,(double)sx*cy,
                      (double)cx*sy,-sx,(double)cx*cy};
    float m[9],origin[3],light[3],uv[4];
    for (unsigned i=0;i<9;i++) m[i]=r[i]*scale;
    memcpy(origin,(const void*)ADDR(MEM32(args+4)),12);
    memcpy(light,(const void*)ADDR(args+32),12);
    for (unsigned i=0;i<4;i++) uv[i]=fo2EffectFloat(0x69bdd0+4*((atlas>>(8*i))&31));
    const float du=uv[2]-uv[0],dv=uv[3]-uv[1];
    const uint32_t tint=MEM32(args+12);
    for (unsigned i=0;i<6;i++) {
        float v[8],n[3];
        memcpy(v,(const void*)ADDR(0x8e4a48+192*(index&15)+32*i),32);
        Fo2EffectVertex* dst=out->vertices+i;
        for (unsigned j=0;j<3;j++) {
            dst->xyz[j]=(double)v[0]*m[j]+(double)v[1]*m[j+3]+(double)v[2]*m[j+6]+origin[j];
            n[j]=(double)v[3]*r[j]+(double)v[4]*r[j+3]+(double)v[5]*r[j+6];
        }
        double intensity=fabs((double)light[2]*n[2]+(double)light[1]*n[1]+(double)light[0]*n[0]);
        uint32_t red,green,blue;
        if (!fo2EffectInteger(((tint>>16)&255)*intensity,cw,&red) ||
            !fo2EffectInteger(((tint>>8)&255)*intensity,cw,&green) ||
            !fo2EffectInteger((tint&255)*intensity,cw,&blue)) return 0;
        dst->color=(tint&0xff000000u)|(red<<16)|(green<<8)|blue;
        dst->uv[0]=(double)du*v[6]+uv[0];
        dst->uv[1]=(double)dv*v[7]+uv[1];
        out->blue=blue;
    }
    return 1;
}
