#pragma once
#include <stdint.h>

// 0x570800. Each source record contains exactly three signed words. An
// eight-byte vector load could cross the end of the last mapped record.
static inline int32_t fo2DecodeTriangle(float* dst,const float* scale,
                                        const void* a,const void* b,const void* c) {
    const void* points[3]={a,b,c};
    const float x=scale[0], y=scale[1], z=scale[2];
    int16_t v[3];
    for (unsigned i=0;i<3;++i) {
        __builtin_memcpy(v,points[i],sizeof v);
        dst[4*i]=v[0]*x;
        dst[4*i+1]=v[1]*y;
        dst[4*i+2]=v[2]*z;
        dst[4*i+3]=0.f;
    }
    return v[2];
}
