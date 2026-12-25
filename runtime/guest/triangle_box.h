#pragma once
#include <math.h>
#include <string.h>

// The lifted 571080 kernel uses a float x87 window. Compile with FP contraction
// disabled. Vertex order, including cyclic rotations, affects the contact sum.
typedef struct { float v[3]; } Fo2Point;
typedef struct { Fo2Point vertices[10], original[3]; } Fo2Polygon;

// -1 asks the caller to use the lifted path for exceptional geometry.
static int fo2ClipTriangle(Fo2Polygon* result, const void* triangle,
                           const void* transform, const void* halfSize) {
    float src[12],m[15],h[3];
    memcpy(src,triangle,sizeof src);
    memcpy(m,transform,sizeof m);
    memcpy(h,halfSize,sizeof h);
    Fo2Point tmp[10], *in=result->vertices, *out=tmp;
    unsigned any=0;
    int rejected=0;
    for (unsigned j=0;j<3;j++) {
        if (!isfinite(h[j]) || h[j]<0) return -1;
        for (unsigned i=0;i<3;i++) {
            const float* p=src+(i==0 ? 0 : i==1 ? 8 : 4);
            float x=((p[0]*m[j]+p[1]*m[j+4])+p[2]*m[j+8])+m[j+12];
            in[i].v[j]=x;
        }
        float a=in[0].v[j],b=in[1].v[j],c=in[2].v[j],t=h[j];
        // A whole slab inside needs no mask bits. After a separating
        // axis still validate the other coordinates for the lifted fallback.
        if (fabsf(a)<=t && fabsf(b)<=t && fabsf(c)<=t) continue;
        if (!isfinite(a) || !isfinite(b) || !isfinite(c)) return -1;
        if (rejected) continue;
        if ((a>t && b>t && c>t) || (a< -t && b< -t && c< -t)) {
            rejected=1;
            continue;
        }
        if (a>t || b>t || c>t) any|=1u<<j;
        if (a< -t || b< -t || c< -t) any|=8u<<j;
    }
    if (rejected) return 0;
    memcpy(result->original,in,sizeof result->original);
    // Plane of the triangle against the support radius of the box.
    float u[3],v[3],n[3];
    for (unsigned j=0;j<3;j++) {
        u[j]=in[1].v[j]-in[0].v[j];
        v[j]=in[2].v[j]-in[0].v[j];
    }
    for (unsigned j=0;j<3;j++) {
        unsigned a=(j+1)%3,b=(j+2)%3;
        n[j]=u[a]*v[b]-u[b]*v[a];
    }
    const float* p=in[0].v;
    float d=(p[2]*n[2]+p[1]*n[1])+p[0]*n[0];
    float r=(h[2]*fabsf(n[2])+h[1]*fabsf(n[1]))+h[0]*fabsf(n[0]);
    if (!isfinite(d) || !isfinite(r)) return -1;
    if (d< -r || d>r) return 0;

    int count=3;
    for (unsigned plane=0;plane<6 && count;plane++) {
        if (!(any & (1u<<plane))) continue;
        unsigned axis=plane%3;
        float limit=plane<3 ? h[axis] : -h[axis];
        int used=0;
        for (int i=0;i<count;i++) {
            const float* a=in[i].v;
            const float* b=in[i+1<count ? i+1 : 0].v;
            int outside=plane<3 ? a[axis]>limit : a[axis]<limit;
            int next=plane<3 ? b[axis]>limit : b[axis]<limit;
            if (outside!=next) {
                if (used>=10) return -1;
                float t=(limit-a[axis])/(b[axis]-a[axis]);
                for (unsigned j=0;j<3;j++) {
                    float x=(b[j]-a[j])*t+a[j];
                    if (!isfinite(x)) return -1;
                    out[used].v[j]=x;
                }
                ++used;
            }
            if (!next) {
                if (used>=10) return -1;
                out[used++]=in[i+1<count ? i+1 : 0];
            }
        }
        Fo2Point* swap=in; in=out; out=swap;
        count=used;
        // A skipped plane must not rotate the remaining polygon.
        any=0;
        for (int i=0;i<count;i++) for (unsigned j=0;j<3;j++) {
            if (in[i].v[j]>h[j]) any|=1u<<j;
            if (in[i].v[j]< -h[j]) any|=8u<<j;
        }
    }
    if (in!=result->vertices) memcpy(result->vertices,in,count*sizeof *in);
    return count;
}
