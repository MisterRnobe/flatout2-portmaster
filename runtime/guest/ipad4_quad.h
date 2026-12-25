#pragma once
#include <stdint.h>
#include <string.h>

// The sorted effect pass consumes 12-byte packed records. Keep each x87
// store to float at its original precision boundary, including the X offset.
typedef struct { float x,y,z; uint32_t color,u,v; } Fo2QuadVertex;
typedef struct { Fo2QuadVertex vertex[4]; } Fo2Quad;
_Static_assert(sizeof(Fo2Quad)==96,"Unexpected quad layout");

static inline float fo2QuadFloat(uint32_t address) {
    float result;
    memcpy(&result,(const void*)ADDR(address),4);
    return result;
}

static inline int fo2BuildQuad(Fo2Quad* out,uint32_t src,uint32_t frame,uint16_t cw) {
    const uint32_t bits=MEM32(src), flags=bits>>24;
    const float x=(double)(bits&4095)*fo2QuadFloat(0x8df964)+fo2QuadFloat(0x8df960);
    const float z=(double)((bits>>12)&4095)*fo2QuadFloat(0x8df974)+fo2QuadFloat(0x8df970);
    const float y=(double)MEM16(src+4)*fo2QuadFloat(0x8df96c)+fo2QuadFloat(0x8df968);
    const double depth=(double)z*fo2QuadFloat(frame+0x58)+(double)y*fo2QuadFloat(frame+0x54)
        +(double)x*fo2QuadFloat(frame+0x50)+fo2QuadFloat(frame+0x5c);
    if (!(depth>=-0x1p63 && depth<0x1p63)) return -1;
    const int32_t alpha=(int32_t)fp_st0_to_i64(depth,0,cw);
    if (alpha<0 || alpha>(int32_t)MEM32(frame+0x6c)) return 0;

    const uint32_t angle=0x8df160+8*MEM8(src+6);
    const uint32_t size=4*(((flags&12)<<6)+MEM8(src+7));
    const uint32_t shape=0x8df978+12*(flags>>4);
    const double dx=fo2QuadFloat(angle), dz=fo2QuadFloat(angle+4);
    const double width=fo2QuadFloat(0x8d9258+size), height=fo2QuadFloat(0x8d8258+size);
    const double rx=dx*width, rz=dz*width;
    const double lean=fo2QuadFloat(shape)*height, bend=fo2QuadFloat(shape+8);
    const float shiftX=lean*dz+rx*bend;
    const double shiftZ=rz*bend-lean*dx;
    const float top=fo2QuadFloat(shape+4)*height+y;
    const float x0=rx+x, x1=x-rx, z0=z+rz, z1=z-rz;
    const uint32_t color=(MEM32(src+8)&0xffffffu)|((uint32_t)(alpha<255?alpha:255)<<24);
    const uint32_t u=0x69bd60+4*(flags&3), v=0x69bd60+4*((flags>>2)&3);
    out->vertex[0]=(Fo2QuadVertex){x0,y,z0,color,MEM32(u+4),MEM32(v+4)};
    out->vertex[1]=(Fo2QuadVertex){x1,y,z1,color,MEM32(u),MEM32(v+4)};
    out->vertex[2]=(Fo2QuadVertex){x1+shiftX,top,shiftZ+z1,color,MEM32(u),MEM32(v)};
    out->vertex[3]=(Fo2QuadVertex){x0+shiftX,top,shiftZ+z0,color,MEM32(u+4),MEM32(v)};
    return 1;
}
