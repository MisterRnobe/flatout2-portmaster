// ARMv7 guest addresses in this freestanding image map directly to RAM.
#include <arm_neon.h>
#include "../runtime/guest/triangle_decode.h"
#include "ipad4_qemu_boot.h"
#define ADDR(a) ((uintptr_t)(uint32_t)(a))
#define MEM32(a) (*(uint32_t*)ADDR(a))
#define MEM16(a) (*(uint16_t*)ADDR(a))
#define fp_push(x) do { *--_st=(float)(x); } while(0)
#define fp_pop() (*_st++)
#define RECOMP_BACKEDGE() ((void)0)
#define CMP_NE(a,b) ((a)!=(b))
enum {FK_ADD,FK_DEC};
#define KERNEL(name) extern "C" __attribute__((noinline)) void name(uint32_t esp, uint32_t esi, uint32_t edx)
KERNEL(decodeLifted) {
    uint32_t eax=esp+0x1f4,ebx,ecx,edi=3,_flag_a,_flag_b,_flag_k,_cf;
    float stack[4], *_st=stack+4;
#include "decode_loop.inc"
}
KERNEL(decodeScalar) {
    MEM32(esp+0x18)=fo2DecodeTriangle((float*)ADDR(esp+0x1f0),(float*)ADDR(esi+12),
        (void*)ADDR(MEM32(edx)),(void*)ADDR(MEM32(edx+4)),(void*)ADDR(MEM32(edx+8)));
}
KERNEL(decodeNeon) {
    auto s=(const float*)ADDR(esi+12);
    auto scale=vcombine_f32(vld1_f32(s),vdup_n_f32(0.f));
    scale=vsetq_lane_f32(s[2],scale,2);
    for (unsigned i=0;i<3;++i) {
        auto src=(const int16_t*)ADDR(MEM32(edx+4*i));
        int16x4_t p={src[0],src[1],src[2],0};
        auto f=vcvtq_f32_s32(vmovl_s16(p));
        vst1q_f32((float*)ADDR(esp+0x1f0+16*i),vmulq_f32(f,scale));
        if (i==2) MEM32(esp+0x18)=src[2];
    }
}
constexpr unsigned N=771;
struct Input { unsigned refs[3]; float scale[3]; int16_t points[3][3]; };
struct Output { unsigned pad[6],last,unused[117]; float triangle[12]; };
static_assert(__builtin_offsetof(Output,triangle)==0x1f0);
static Input input[N];
static Output outputs[3][N];
template<unsigned version> __attribute__((noinline)) unsigned measure() {
    unsigned start=ticks();
    for(unsigned i=0;i<N;++i) {
        auto decode=version==0 ? decodeLifted : version==1 ? decodeScalar : decodeNeon;
        decode((uintptr_t)&outputs[version][i],(uintptr_t)&input[i],(uintptr_t)&input[i]);
    }
    return ticks()-start;
}
extern "C" void bench() {
    unsigned seed=403, errors=0;
    for (auto& item:input) for(unsigned j=0;j<3;++j) {
        item.refs[j]=(uintptr_t)item.points[j];
        item.scale[j]=(j==1 ? -1.f : 1.f)*(1+seed%127)/4096;
        for (auto& x:item.points[j]) {
            seed=1664525u*seed+1013904223u;
            x=int16_t(seed>>16);
        }
    }
    input[0].points[0][0]=-32768;
    input[0].points[0][1]=32767;
    unsigned t=ticks();
    asm volatile(".rept 16000; nop; .endr" ::: "memory");
    unsigned k=ticks()-t;
    unsigned a=measure<0>(),b=measure<1>(),c=measure<2>();
    for(unsigned j=1;j<=2;++j) {
        auto x=(const uint8_t*)outputs[0],y=(const uint8_t*)outputs[j];
        for(unsigned i=0;i<sizeof outputs[0];++i) errors+=x[i]!=y[i];
    }
    host(4,"ticks_16000_nop="); print(k);
    host(4," lifted="); print(a); host(4," scalar="); print(b); host(4," neon="); print(c);
    host(4," mismatches="); print(errors);
    host(4,errors ? "\nFAIL\n" : "\nPASS\n");
    host(0x18,reinterpret_cast<void*>(0x20026));
}
