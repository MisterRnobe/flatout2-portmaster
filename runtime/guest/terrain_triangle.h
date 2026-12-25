#pragma once
#include <math.h>

// 562DA0 tests projections in world and box axes only. Keep the original
// addition order for each vertex, including the asymmetry in Y and Z.
static inline int fo2TerrainTriangle(const float* tri,const float* matrix,
                                     const float* half,const float* upper,const float* lower) {
    for (unsigned j=0;j<3;j++) {
        float a=tri[j],b=tri[j+4],c=tri[j+8];
        if (!isfinite(a) || !isfinite(b) || !isfinite(c) ||
            !isfinite(upper[j]) || !isfinite(lower[j])) return -1;
        if ((a>upper[j] && b>upper[j] && c>upper[j]) ||
            (a<lower[j] && b<lower[j] && c<lower[j])) return 0;
    }
    for (unsigned j=0;j<3;j++) {
        const float* m=matrix+j;
        float x[3];
        for (unsigned i=0;i<3;i++) {
            const float* p=tri+i*4;
            float a=p[0]*m[0], b=p[1]*m[4], c=p[2]*m[8];
            float dot=(!j || i==1) ? (c+a)+b : i==0 ? (c+b)+a : (b+a)+c;
            x[i]=dot+m[12];
        }
        float h=half[j];
        if (!isfinite(h) || !isfinite(x[0]) || !isfinite(x[1]) || !isfinite(x[2])) return -1;
        if ((x[0]>h && x[1]>h && x[2]>h) || (x[0]<-h && x[1]<-h && x[2]<-h)) return 0;
    }
    return 1;
}
