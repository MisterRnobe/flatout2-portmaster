#pragma once
#include <stdint.h>
#ifdef FO2_RUST_LEAF
extern int fo2_leaf_rust(const int32_t*,const int32_t*,const float*,const float*,const float*);
extern int fo2_leaf_rust_simd(const int32_t*,const int32_t*,const float*,const float*,const float*);
#endif

// 562BB0 in recomp_0021 uses a float x87 window. Keep each rounding
// boundary, including the final subtraction. Compile with -ffp-contract=off.
static inline int fo2LeafScalar(const int32_t *lo,const int32_t *hi,const float *scale,
                                const float *basis,const float *bounds) {
    float center[3], span[3];
    for (unsigned i=0;i<3;i++) {
        float a=(float)lo[i]*scale[i], b=(float)hi[i]*scale[i];
        center[i]=basis[12+i]-(a+b);
        span[i]=b-a;
    }
    for (unsigned i=0;i<3;i++) {
        float x=(center[0]*basis[i]+center[1]*basis[4+i])+center[2]*basis[8+i];
        float r=((span[0]*bounds[i]+span[1]*bounds[4+i])+span[2]*bounds[8+i])+bounds[12+i];
        if (r-__builtin_fabsf(x)<0.f) return 0;
    }
    return 1;
}

#if defined(__ARM_NEON)
#include <arm_neon.h>
static inline float32x4_t fo2LeafProject(float32x4_t v,const float *m) {
    float32x4_t x=vmulq_n_f32(vld1q_f32(m),vgetq_lane_f32(v,0));
    x=vmlaq_n_f32(x,vld1q_f32(m+4),vgetq_lane_f32(v,1));
    return vmlaq_n_f32(x,vld1q_f32(m+8),vgetq_lane_f32(v,2));
}
static inline int fo2LeafNeon(const int32_t *lo,const int32_t *hi,const float *scale,
                              const float *basis,const float *bounds) {
    // The integer bounds and scale only own three words each.
    float32x4_t s={scale[0],scale[1],scale[2],0.f};
    int32x4_t l={lo[0],lo[1],lo[2],0}, h={hi[0],hi[1],hi[2],0};
    float32x4_t a=vmulq_f32(vcvtq_f32_s32(l),s), b=vmulq_f32(vcvtq_f32_s32(h),s);
    float32x4_t center=vsubq_f32(vld1q_f32(basis+12),vaddq_f32(a,b));
    float32x4_t x=fo2LeafProject(center,basis);
    float32x4_t r=vaddq_f32(fo2LeafProject(vsubq_f32(b,a),bounds),vld1q_f32(bounds+12));
    uint32x4_t miss=vcltq_f32(vsubq_f32(r,vabsq_f32(x)),vdupq_n_f32(0.f));
    return !(vgetq_lane_u32(miss,0)|vgetq_lane_u32(miss,1)|vgetq_lane_u32(miss,2));
}
#endif

#ifdef FO2_LEAF_AUDIT
#include <stdio.h>
#ifdef FO2_RUST_LEAF
static inline void fo2RustLeafAudit(unsigned reference,unsigned scalar,unsigned simd) {
    static __thread unsigned calls,scalarErrors,simdErrors;
    scalarErrors+=reference!=scalar;
    simdErrors+=reference!=simd;
    if (++calls==1 || calls%10000==0 ||
        ((reference!=scalar || reference!=simd) && scalarErrors+simdErrors<=10))
        fprintf(stderr,"[FO2 RUST LEAF] calls=%u scalarErrors=%u simdErrors=%u\n",
                calls,scalarErrors,simdErrors);
}
#endif
static inline void fo2LeafAudit(unsigned reference,unsigned scalar,unsigned neon) {
    static __thread unsigned calls,scalarErrors,neonErrors;
    scalarErrors+=reference!=scalar;
    neonErrors+=reference!=neon;
    if (++calls==1 || calls%10000==0 ||
        ((reference!=scalar || reference!=neon) && scalarErrors+neonErrors<=10))
        fprintf(stderr,"[FO2 LEAF] calls=%u scalarErrors=%u neonErrors=%u\n",
                calls,scalarErrors,neonErrors);
}
#endif
