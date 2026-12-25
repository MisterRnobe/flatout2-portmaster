#pragma once
#include "terrain_triangle.h"
#include "wheel_face.h"
#include "wheel_edge.h"
#include <stdio.h>
#include <string.h>

extern int fo2WheelMode, fo2WheelLiftFace;
void fo2WheelSweep(Fo2WheelCache* cache);

enum { WheelTerrain, WheelPlane, WheelFace, WheelEdge };
static inline void fo2WheelAudit(unsigned kind, int mismatch) {
    static const char* const names[]={"terrain","plane","face","edge"};
    static __thread unsigned calls[4],errors[4];
    errors[kind]+=!!mismatch;
    if (++calls[kind]==1 || calls[kind]%50000==0 || (mismatch && errors[kind]<=5))
        fprintf(stderr,"[FO2 WHEEL] part=%s calls=%u errors=%u\n",
                names[kind],calls[kind],errors[kind]);
}

static inline void fo2WheelFaceAudit(unsigned expected,unsigned actual,unsigned edges,unsigned observed) {
    static __thread unsigned results,branches;
    results+=expected!=actual;
    branches+=edges!=observed;
    if ((expected!=actual || edges!=observed) && results+branches<=10)
        fprintf(stderr,"[FO2 FACE] native=%u lifted=%u edges=%u observed=%u results=%u branches=%u\n",
                expected,actual,edges,observed,results,branches);
    fo2WheelAudit(WheelFace,expected!=actual || edges!=observed);
}
