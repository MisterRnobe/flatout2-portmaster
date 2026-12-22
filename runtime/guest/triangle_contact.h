#pragma once
#include "triangle_box.h"
#include <stdint.h>

typedef struct {
    Fo2Point world, normal, velocity, local;
    float depth;
    uint32_t surface;
} Fo2Contact;
_Static_assert(sizeof(Fo2Contact)==56,"Unexpected guest contact layout");

static inline float fo2Dot(Fo2Point a,Fo2Point b) {
    return (a.v[2]*b.v[2]+a.v[1]*b.v[1])+a.v[0]*b.v[0];
}
static inline Fo2Point fo2Face(const Fo2Point* p) {
    Fo2Point n;
    for (int i=0;i<3;i++) {
        int j=(i+1)%3,k=(i+2)%3;
        n.v[i]=(p[1].v[j]-p[0].v[j])*(p[2].v[k]-p[0].v[k])
              -(p[1].v[k]-p[0].v[k])*(p[2].v[j]-p[0].v[j]);
    }
    return n;
}
static inline float fo2Overlap(float lo,float hi,float radius) {
    float a=hi-(-radius),b=radius-lo;
    return a<b ? a : b;
}

// 570910: signed overlap on the three box axes, face normal, and up to
// nine edge cross axes. Use the second endpoint for the edge projection.
static float fo2Depth(const Fo2Point* p,const float* h,uint32_t skip) {
    float depth=INFINITY;
    for (int j=0;j<3;j++) {
        float a=p[0].v[j],b=p[1].v[j],c=p[2].v[j];
        float lo=b<c?b:c,hi=b>c?b:c;
        float d=fo2Overlap(a<lo?a:lo,a>hi?a:hi,h[j]);
        if (d<depth) depth=d;
    }
    Fo2Point n=fo2Face(p);
    float radius=(fabsf(n.v[2])*h[2]+fabsf(n.v[1])*h[1])+fabsf(n.v[0])*h[0];
    float pos=fo2Dot(p[0],n);
    float d=fo2Overlap(pos,pos,radius)/sqrtf(fo2Dot(n,n));
    if (!isfinite(d)) return NAN;
    if (d<depth) depth=d;
    for (int axis=0;axis<3;axis++) {
        int j=(axis+1)%3,k=(axis+2)%3;
        for (int i=0;i<3;i++) {
            if (skip & (1u<<i)) continue;
            const float* a=p[i].v;
            const float* b=p[(i+1)%3].v;
            const float* c=p[(i+2)%3].v;
            float x=b[k]-a[k],y=a[j]-b[j];
            float length2=y*y+x*x;
            if (length2<=0.00002f) continue;
            float r=fabsf(y)*h[k]+fabsf(x)*h[j];
            float u=x*b[j]+y*b[k],v=y*c[k]+x*c[j];
            d=fo2Overlap(u<v?u:v,u>v?u:v,r)/sqrtf(length2);
            if (!isfinite(d)) return NAN;
            if (d<depth) depth=d;
        }
    }
    return depth;
}

// 571080 after clipping. No guest writes until the entire contact is valid.
static int fo2FinishContact(Fo2Contact* dst,const Fo2Polygon* poly,int count,
                            const void* triangle,const void* world,const void* halfSize,
                            const void* body,uint32_t surface,uint32_t skip,int detailed) {
    if (count<=0) return count;
    float h[3],m[15],omega[3],linear[3],origin[3];
    const unsigned char* object=body;
    memcpy(h,halfSize,sizeof h);
    memcpy(m,world,sizeof m);
    memcpy(origin,object+0x30,sizeof origin);
    memcpy(linear,object+0xd0,sizeof linear);
    memcpy(omega,object+0xe0,sizeof omega);
    Fo2Point p[3];
    for (int i=0;i<3;i++)
        memcpy(p+i,(const unsigned char*)triangle+(i==0?0:i==1?32:16),12);
    Fo2Point n=fo2Face(p);
    float scale=1.f/(float)count;
    float* q=dst->local.v;
    for (int i=0;i<3;i++) {
        float sum=0;
        for (int j=0;j<count;j++) sum+=poly->vertices[j].v[i];
        q[i]=sum*scale;
    }
    float arm[3];
    for (int i=0;i<3;i++) {
        dst->world.v[i]=((q[0]*m[i]+q[1]*m[i+4])+q[2]*m[i+8])+m[i+12];
        arm[i]=dst->world.v[i]-origin[i];
    }
    for (int i=0;i<3;i++) {
        int j=(i+1)%3,k=(i+2)%3;
        dst->velocity.v[i]=(omega[j]*arm[k]-omega[k]*arm[j])+linear[i];
    }
    float speed=fo2Dot(dst->velocity,n);
    if (!isfinite(speed)) return -1;
    if (speed>=0) return 0;
    float inv=1.f/sqrtf(fo2Dot(n,n));
    if (!isfinite(inv)) return -1;
    for (int i=0;i<3;i++) dst->normal.v[i]=n.v[i]*inv;
    if (detailed) dst->depth=fo2Depth(poly->original,h,skip);
    else {
        float x=h[0]-fabsf(q[0]),y=h[1]-fabsf(q[1]),z=h[2]-fabsf(q[2]);
        float yz=z<y?z:y;
        dst->depth=yz<x?yz:x;
    }
    dst->surface=surface;
    return isfinite(dst->depth)?1:-1;
}
