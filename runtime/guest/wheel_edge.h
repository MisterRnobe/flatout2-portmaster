#pragma once
#include <stdint.h>

// 5298B0. Edge and sweep each hold an origin followed by a delta.
// Keep x87 double temporaries and the original float spills at root selection.
static inline int fo2WheelEdge(const float* edge,const float* sweep,float radius,
                               float* best,float* out) {
    double x=(double)sweep[0]-edge[0], y=(double)sweep[1]-edge[1], z=(double)sweep[2]-edge[2];
    double a=edge[3], b=edge[4], c=edge[5], u=sweep[3], v=sweep[4], w=sweep[5];
    double dv=(float)((z*w+y*v)+x*u), dd=(float)((z*z+y*y)+x*x);
    double ve=(float)((w*c+v*b)+u*a), ee=(float)((a*a+b*b)+c*c);
    double vv=(float)((u*u+v*v)+w*w);
    double A=(float)(ve*ve-vv*ee), r=radius;
    if (__builtin_fabs(A)>=0.0001f) {
        double de=(z*c+y*b)+x*a;
        double B=2*(ve*de-ee*dv);
        double C=((ee*r)*r+de*de)-ee*dd;
        double disc=B*(float)B-4*(C*A);
        if (!(disc>0)) return 0;
        double root=__builtin_sqrt(disc), scale=0.5/A;
        double t=(float)((root-(float)B)*scale);
        double second=(-(float)B-root)*scale;
        if (t>=second) t=(float)second;
        if (!(t>=0 && t<*best)) return 0;
        double px=(float)((t*u+sweep[0])-edge[0]);
        double py=(t*v+sweep[1])-edge[1];
        double pz=(double)(float)(t*w+sweep[2])-edge[2];
        double projection=(pz*c+py*b)+px*a;
        if (projection>=0 && (float)projection<=ee) {
            double k=(float)projection/ee;
            *best=(float)t;
            out[0]=k*a+edge[0]; out[1]=k*b+edge[1]; out[2]=k*c+edge[2];
            return 1;
        }
    }
    // Parallel motion or a root outside the segment: test the start vertex.
    double B=2*dv, disc=B*(float)B-4*((dd-r*r)*vv);
    if (!(disc>0)) return 0;
    double root=(float)__builtin_sqrt(disc), scale=(float)(0.5/vv);
    double t=(root-(float)B)*scale, second=(float)((-(float)B-root)*scale);
    if (t>=second) t=second;
    if (!(t>=0 && t<*best)) return 0;
    *best=t;
    out[0]=edge[0]; out[1]=edge[1]; out[2]=edge[2];
    return 1;
}

// Lifetime is exactly one 42BCC0 call. All four probes use radius 0.05.
// Store both normals: testing the unscaled dot preserves the sign at grazing angles.
typedef struct {
    float raw[3], unit[3], inverse, plane;
} Fo2WheelPlane;
typedef struct {
    uint64_t valid;
    Fo2WheelPlane planes[64];
} Fo2WheelCache;
