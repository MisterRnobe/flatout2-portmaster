#pragma once

// 5291D0, barycentric test without division. The x87 window uses doubles,
// but the first edge, four dot products and the saved numerator spill to float.
static inline int fo2WheelFace(const float* a, const float* b, const float* c,
                               const float* point, unsigned* edges) {
    double u[3],v[3],d[3];
    for (unsigned j=0;j<3;j++) {
        d[j]=(float)((double)b[j]-a[j]);
        u[j]=(double)c[j]-a[j];
        v[j]=(double)point[j]-a[j];
    }
    const double ud=(float)((u[2]*d[2]+u[0]*d[0])+u[1]*d[1]);
    const double uu=(float)((u[2]*u[2]+u[1]*u[1])+u[0]*u[0]);
    const double vd=(float)((v[2]*d[2]+v[1]*d[1])+v[0]*d[0]);
    const double vu=(float)((v[2]*u[2]+v[1]*u[1])+v[0]*u[0]);
    const double s=vd*uu-vu*ud;
    if (s<0) return 0;
    const double dd=(d[2]*d[2]+d[0]*d[0])+d[1]*d[1];
    const double t=vu*dd-vd*ud;
    if (t<0) return 0;
    ++*edges;  // 5292F5 is a backward conditional branch even when not taken.
    return uu*dd-ud*ud >= (float)s+t;
}
