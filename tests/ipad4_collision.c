#include <stdint.h>
#include <stddef.h>
#include "boot.inc"
#include "flags.inc"
#define INFINITY __builtin_inff()
#define sqrt __builtin_sqrtf
#define NAN __builtin_nanf("")
static int64_t g_st_i64[8];
#define RECOMP_REGS_OUT()
#define RECOMP_REGS_IN()
#include "../runtime/guest/triangle_contact.h"
#include "../runtime/guest/triangle_decode.h"
static unsigned char ram[0x900000] __attribute__((aligned(16)));
#define ADDR(a) (ram+(uint32_t)(a))
#define MEM8(a) (*ADDR(a))
#define MEM16(a) (*(uint16_t*)ADDR(a))
#define MEM32(a) (*(uint32_t*)ADDR(a))
#define MEM64(a) (*(uint64_t*)ADDR(a))
#define LO8(a) ((uint8_t)(a))
#define HI8(a) ((uint8_t)((a)>>8))
#define SET_LO8(a,b) ((a)=((a)&~255u)|(uint8_t)(b))
#define PUSH32(s,v) do { uint32_t val=(v); (s)-=4; MEM32(s)=val; } while(0)
#define POP32_VAL(s) ((s)+=4,MEM32((s)-4))
#define RECOMP_RETADDR 0
#define RECOMP_REGS_LOCALS float window[32], *_st=window+16;
#define _fp_top ((int)(window+16-_st))
#define fp_push(x) do { __typeof__(*_st) val=(x); *--_st=val; } while(0)
#define fp_pop() (*_st++)
#define fp_xch(i) do {__typeof__(*_st) tmp=_st[i];_st[i]=_st[0];_st[0]=tmp;} while(0)
#if defined(FO2_RUST_TREE) || defined(FO2_RUST_WHEEL)
static uint32_t queryControl;
#endif
#if defined(WHEELS) || defined(VERIFY_TREE) || defined(QUERY_ROUNDING)
// Terrain fixtures fit int32. Default rounding is nearest, ties to even.
static int64_t queryBound(float v) {
    int n=(int)v;
#if defined(VERIFY_TREE) || defined(VERIFY_WHEEL)
    switch((queryControl>>10)&3) {
        case 1:return n-(v<n);
        case 2:return n+(v>n);
        case 3:return n;
    }
#endif
    float rem=__builtin_fabsf(v-n);
    if (rem>0.5f || (rem==0.5f && (n&1))) n+=v<0?-1:1;
    return n;
}
#define fp_st0_to_i64(v,s,c) queryBound(v)
#else
// Inputs have integral scaled query bounds within signed 32-bit range.
#define fp_st0_to_i64(v,s,c) ((int64_t)(int32_t)(v))
#endif
static uint32_t esp,eax,ebx,ecx,edx,esi,edi,ebp,nfs_icall_va;
static uint32_t g_backedges;
static int fo2ClipMode,fo2DecodeMode,fo2TreeMode,fo2ReaderMode;
static volatile unsigned errors;
#ifdef WHEELS
#include "../runtime/guest/wheel_face.h"
#include "../runtime/guest/wheel_edge.h"
static int wheelFaceNative, wheelEdgeNative, wheelPlanes;
static double resultFP;
#define FP_RESULT(f) (f==sub_00570910 || f==sub_00529300)
#else
static float resultFP;
#define FP_RESULT(f) (f==sub_00570910)
#endif
#define RECOMP_CALL(f) do { PUSH32(esp,0); f(); if (FP_RESULT(f)) fp_push(resultFP); } while(0)
#define RECOMP_ENTER(x) const int returnsFP=(x)==0x570910 || (x)==0x529300
#define RECOMP_RETURN() do { if (_fp_top!=returnsFP) errors++; if (returnsFP) resultFP=_st[0]; return; } while(0)
#define RECOMP_FLAGS_OUT()
#define RECOMP_FLAGS_IN()
#define RECOMP_BACKEDGE() (++g_backedges)
#define recomp_yield_hook 0
#define RECOMP_YIELD_EVERY 65536
#define NFS_CALLER_SAVE
#define NFS_CALLER_RESTORE
#define NFS_ICALL_RECORD(x)
#define NFS_ICALL_COUNT()
#define RECOMP_ICALL(x) do { PUSH32(esp,0); resolve(x)(); } while(0)
#define mach_absolute_time() 0
#define fo2DecodeAudit(...)
#define fo2ClipAudit(...)
#define fo2ContactAudit(...)
typedef void (*Reader)(void);
static Reader resolve(unsigned va);

#ifdef TERRAIN
#include "../runtime/guest/terrain_triangle.h"
static int terrainNative;
#endif
#ifdef WHEEL_FIXED
#define terrainNative (WHEEL_FIXED&1)
#define wheelFaceNative (WHEEL_FIXED&2)
#define wheelEdgeNative (WHEEL_FIXED&4)
#define wheelPlanes (WHEEL_FIXED&8)
#endif
#ifdef LEAF_TEST
static unsigned leafMode;
#include "../runtime/guest/ipad4_leaf.h"
#ifdef FO2_LEAF_OUTLINE
// External visibility preserves the C ABI, including the fifth argument.
__attribute__((noinline)) int leafScalarC(const int32_t *l,const int32_t *h,const float *s,
                                          const float *a,const float *b) {
    return fo2LeafScalar(l,h,s,a,b);
}
__attribute__((noinline)) int leafNeonC(const int32_t *l,const int32_t *h,const float *s,
                                        const float *a,const float *b) {
    return fo2LeafNeon(l,h,s,a,b);
}
#define fo2LeafScalar leafScalarC
#define fo2LeafNeon leafNeonC
#endif
#endif
#ifdef FO2_RUST_CONTACT
#include "../runtime/guest/rust/contact.h"
static unsigned contactMode;
#endif
#ifdef FO2_RUST_TREE
#include "../runtime/guest/rust/contact.h"
static unsigned treeMode;
typedef struct {
    unsigned rawHits,leafCount,recordCount;
    unsigned leaves[256*2],records[256*4],reduced[5*14];
} QueryScratch;
_Static_assert(sizeof(QueryScratch)==6436,"Rust scratch layout");
static QueryScratch queryScratch;
extern int query_terrain_contacts(void*,unsigned,unsigned,unsigned,unsigned,unsigned,
                                  unsigned,int,unsigned,QueryScratch*,unsigned*,void*);
extern void transform_box_bounds(float*,const float*,const float*,const float*);
extern void transform_box_bounds_simd(float*,const float*,const float*,const float*);
extern int reduce_contacts(const void*,unsigned,unsigned,void*,unsigned*);
extern int expand_collision_leaves(const void*,unsigned,const void*,unsigned,unsigned,void*,unsigned,unsigned*);
extern int collect_collision_leaves(const void*,unsigned,const void*,const void*,const void*,const void*,
                                    const void*,const void*,const void*,void*,unsigned*);
extern int collect_triangle_contacts(const void*,unsigned,const void*,unsigned,const void*,const void*,
                                     const void*,const void*,const void*,const void*,int,void*,unsigned*);
#endif
#ifdef VERIFY_TREE
static void checkBounds(void);
static void checkRecords(void);
static void checkLeaves(void);
static void checkContacts(void);
static void checkReduction(void);
#endif
#ifdef FO2_RUST_WHEEL
static unsigned wheelScratch[18432/4];
extern int query_wheel_triangles(void*,unsigned,unsigned,unsigned,unsigned,unsigned,
                                 unsigned,unsigned,unsigned,unsigned,void*,unsigned*);
#endif
#ifdef FO2_RUST_SWEEP
static Fo2WheelCache suspensionCache;
extern int update_wheel_suspension(void*,unsigned,unsigned,unsigned,unsigned,unsigned,
                                   unsigned*,Fo2WheelCache*,unsigned*,unsigned);
extern int sweep_wheel_sphere(const void*,unsigned,const void*,float,float*,void*,unsigned,Fo2WheelCache*,unsigned*);
_Static_assert(sizeof(Fo2WheelCache)==2056,"Plane cache layout");
#ifdef WHEEL_FIXED
#define rustQuery (WHEEL_FIXED&16)
#define rustSweep (WHEEL_FIXED&32)
#define rustSuspension (WHEEL_FIXED&64)
#else
static unsigned rustQuery,rustSweep,rustSuspension;
#endif
#endif
#include "lift.inc"
// Both reader addresses fit in the two resident slots. No host lookup misses.
static volatile uint64_t cached[2];
static Reader resolve(unsigned va) {
    for(unsigned i=0;i<2;++i) {
        uint64_t e=__atomic_load_n(cached+i,__ATOMIC_RELAXED);
        if ((e>>32)==va) return (Reader)(uintptr_t)e;
    }
#if defined(VERIFY_TREE) || defined(VERIFY_WHEEL)
    if (va==0x56ce10) return sub_0056CE10;
    if (va==0x56cfa0) return sub_0056CFA0;
    if (va==0x56d120) return sub_0056D120;
    if (va==0x56d250) return sub_0056D250;
#endif
    errors++;
    if (va==0x56d1c0) return sub_0056D1C0;
    if (va==0x56d330) return sub_0056D330;
    if (va!=0x56ce10) errors++;
    return sub_0056CE10;
}
void __aeabi_memcpy(void* dst,const void* src,unsigned n) {
    for(unsigned i=0;i<n;++i) ((char*)dst)[i]=((const char*)src)[i];
}
void __aeabi_memcpy4(void* d,const void* s,unsigned n) { __aeabi_memcpy(d,s,n); }
void __aeabi_memmove(void* dst,const void* src,unsigned n) {
    if ((uintptr_t)dst<(uintptr_t)src) __aeabi_memcpy(dst,src,n);
    else while(n) { --n; ((char*)dst)[n]=((const char*)src)[n]; }
}
enum { BODY=4096, SHAPE=8192, WORLD=12288, TREE=16384, DATA=20480, VERT=24576,
       MAT=28672, OUTPUT=32768, STACK=65536 };
#define F(a) (*(float*)ADDR(a))
#ifdef WHEELS
#include "ipad4_wheels.inc"
#else
static void scene(unsigned kind) {
#include "constants.inc"
    for(unsigned a=0;a<3;a++) {
        F(BODY+20*a)=1;
        F(SHAPE+20+4*a)=1;
        F(WORLD+4*a)=16;
        F(WORLD+12+4*a)=1.f/16;
        MEM32(WORLD+24+4*a)=-256;
        MEM32(WORLD+36+4*a)=256;
    }
    F(BODY+0xd4)=-1;
#ifdef TERRAIN
    F(BODY+8)=F(BODY+32)=0;
    // A quarter turn and a narrower local Z axis give distinct projections.
    if(kind==3) {
        F(BODY)=F(BODY+40)=0;
        F(BODY+8)=1;
        F(BODY+32)=-1;
        F(SHAPE+28)=0.25f;
    }
#endif
    F(BODY+48)=kind==5?2:0;
    MEM32(BODY+0xbc)=SHAPE;
    MEM32(WORLD+52)=TREE;
    MEM32(WORLD+56)=DATA;
    MEM32(WORLD+60)=VERT;
    MEM8(MAT+12)=1;
    MEM32(TREE)=(8<<8)|4;
    MEM32(TREE+4)=8|(-8u<<16);
    for(unsigned side=0;side<2;side++) {
        unsigned n=kind==0 ? 1:4;
        unsigned data=DATA+side*64;
        MEM32(TREE+8+8*side)=(side*64<<9)|((side?5:3)<<6)|7;
        MEM32(TREE+12+8*side)=n|((side*64)<<13)|((kind==4 && !side)<<7);
        for(unsigned j=0;j<n;j++) {
            unsigned base=9*j;
            unsigned p=data+j*(side?3:4);
            MEM8(p)=0;
            if(side) {
                unsigned packed=base|((base+3)<<5)|((base+6)<<10);
                MEM8(p+1)=packed; MEM8(p+2)=packed>>8;
            } else {
                MEM8(p+1)=base; MEM8(p+2)=base+3; MEM8(p+3)=base+6;
            }
            int x=side?4:-6, z=(int)j*4-10;
            if(kind==1) z+=80;
            if(kind==6) x+=(side?80:-80);
            if(kind==4) z+=12;
            if(kind==5) x+=32;
            for(unsigned k=0;k<3;k++) {
                unsigned v=VERT+side*128+2*base+6*k;
                MEM16(v)=x+(k==2?4:0);
                MEM16(v+2)=kind==7 ? (side?80:-80) : -12;
                MEM16(v+4)=z+(k==1?4:0);
            }
        }
    }
}
#ifdef TERRAIN
enum { STRIDE=64, LIMIT=64 };
#else
enum { STRIDE=56, LIMIT=32 };
#endif
static unsigned char expected[LIMIT*STRIDE];
static unsigned count;
#ifdef FO2_RUST_WHEEL
#include "ipad4_wheel_query.inc"
#else
#ifdef VERIFY_TREE
#include "ipad4_tree_verify.inc"
#define QUERY_COUNT 2048
#else
#define QUERY_COUNT 8
#endif
#ifdef VERIFY_LEAF
#include "ipad4_leaf.inc"
#endif
void bench(void) {
#ifdef VERIFY_LEAF
    verifyLeaf();
#endif
    cached[0]=((uint64_t)0x56d1c0<<32)|(uintptr_t)sub_0056D1C0;
    cached[1]=((uint64_t)0x56d330<<32)|(uintptr_t)sub_0056D330;
#ifdef TERRAIN
    const unsigned masks[]={0,1};
#else
#ifdef FO2_RUST_TREE
#ifdef VERIFY_TREE
    verifyBounds();
    verifyReduction();
    verifyReaders();
#endif
    const unsigned masks[]={0,15,79,31,47,95,111,63,127,143,159,175,191};
#elif defined(FO2_RUST_CONTACT)
    const unsigned masks[]={0,15,31,47,63};
#elif defined(FO2_RUST_LEAF)
    const unsigned masks[]={0,15,31,47,63,79};
#elif defined(LEAF_TEST)
    const unsigned masks[]={0,15,31,47};
#else
    const unsigned masks[]={0,1,2,3,4,8,15};
#endif
#endif
    for(unsigned kind=0;kind<QUERY_COUNT;kind++) for(unsigned i=0;i<sizeof(masks)/sizeof(masks[0]);i++) {
        unsigned mode=masks[i];
        eax=ebx=ecx=edx=esi=edi=ebp=g_backedges=0;
        for(unsigned j=STACK-16384;j<STACK;j+=4) MEM32(j)=0;

        for(unsigned j=0;j<sizeof(expected);j++) MEM8(OUTPUT+j)=0xa5;
        MEM32(OUTPUT-4)=MEM32(OUTPUT+sizeof(expected))=0xdeadbeef;
#ifdef VERIFY_TREE
        scene(kind%8);
        varyTree(kind);
#else
        scene(kind);
#endif
        esp=STACK;
#ifdef TERRAIN
        terrainNative=mode;
        PUSH32(esp,1); PUSH32(esp,LIMIT); PUSH32(esp,OUTPUT); PUSH32(esp,MAT);
        PUSH32(esp,BODY); PUSH32(esp,SHAPE+8); PUSH32(esp,WORLD);
#else
#ifdef LEAF_TEST
        leafMode=mode>>4;
#endif
#ifdef FO2_RUST_CONTACT
        contactMode=mode>>4;
#endif
#ifdef FO2_RUST_TREE
        treeMode=mode>>4;
#endif
        fo2TreeMode=mode&1;
        fo2ReaderMode=mode&2;
        fo2DecodeMode=(mode&4)?2:0;
        fo2ClipMode=(mode&8)?4:0;
        PUSH32(esp,kind!=3); PUSH32(esp,5); PUSH32(esp,MAT); PUSH32(esp,OUTPUT);
        PUSH32(esp,BODY); PUSH32(esp,WORLD); PUSH32(esp,0);
#endif
        PUSH32(esp,0);
        unsigned begin=ticks();
#ifdef TERRAIN
        sub_005630D0();
#else
        sub_00570040();
#endif
        unsigned elapsed=ticks()-begin;
#ifndef VERIFY_TREE
        host(4," t="); print(elapsed);
#endif
        if (MEM32(OUTPUT-4)!=0xdeadbeef || MEM32(OUTPUT+sizeof(expected))!=0xdeadbeef) errors++;
#ifdef FO2_RUST_TREE
        const unsigned compareBytes=sizeof(expected);
#else
        const unsigned compareBytes=STRIDE*(mode?count:eax);
#endif
        if (eax>LIMIT) errors++;
        else if (!mode) {
            count=eax;
            for(unsigned j=0;j<compareBytes;j++) expected[j]=MEM8(OUTPUT+j);
        } else {
            errors+=count!=eax;
            for(unsigned j=0;j<compareBytes;j++) errors+=expected[j]!=MEM8(OUTPUT+j);
        }
#ifdef VERIFY_TREE
        static unsigned prevEdges,prevOut;
        if(treeMode==10) {prevEdges=g_backedges; prevOut=MEM32(STACK-16);}
        if(treeMode==11) {
            errors+=g_backedges!=prevEdges || MEM32(STACK-16)!=prevOut;
            errors+=queryScratch.leafCount*2!=leafCount || queryScratch.rawHits*14!=rawCount;
            for(unsigned j=0;j<leafCount;j++) errors+=queryScratch.leaves[j]!=savedLeaves[j];
            if(leafCount) {
                errors+=queryScratch.recordCount*4!=recordWords;
                for(unsigned j=0;j<recordWords;j++) errors+=queryScratch.records[j]!=savedRecords[j];
            }
        }
        errors+=esp!=STACK;
#else
        host(4," edges="); print(g_backedges); host(4," n="); print(eax); host(4," err="); print(errors+(esp!=STACK));
#endif
    }
#ifdef VERIFY_TREE
    host(4,"queries="); print(searches); host(4," leaves="); print(leaves);
    host(4," hits="); print(hits); host(4," errors="); print(errors);
    verifyQueryTransforms();
    verifyTerrainClip();
    verifyPackedContacts();
#endif
    host(4,"\n"); host(0x18,(void*)0x20026);
}

#endif

#endif
