"""Compare the iPad effect with the private lift and its matrix helper."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'scripts'))
from ipad4_effect6 import adapt_effect6


def routine(source, name):
    start = source.index('void sub_' + name + '(void) {')
    return source[start:source.index('\n}', start)+2]


matrix = routine((root / 'work/gen/recomp_0017.c').read_text(), '0052A250')
effect = routine(adapt_effect6((root / 'work/gen/recomp_0023.c').read_text()), '005A03A0')
code = r'''
#include "recomp_types.h"
#include <assert.h>
#include <stdio.h>
#include <math.h>
#undef ADDR
static unsigned char ram[0x900000];
#define ADDR(a) (ram+(uint32_t)(a))
#include "ipad4_effect6.h"
#undef g_st_i64
#define g_st_i64 ((int64_t[8]){0})
#undef fp_push
#undef fp_pop
#undef fp_xch
#undef RECOMP_BACKEDGE
#undef RECOMP_ENTER
#undef RECOMP_CALL
#undef RECOMP_FLAGS_OUT
#undef RECOMP_FLAGS_IN
#undef RECOMP_RETURN
#define fp_push(x) do { double val=(x); *--_st=val; } while(0)
#define fp_pop() (*_st++)
#define fp_xch(i) do { double tmp=_st[i]; _st[i]=_st[0]; _st[0]=tmp; } while(0)
#define RECOMP_BACKEDGE() (++edges)
#define RECOMP_ENTER(va) ((void)0)
#define RECOMP_CALL(fn) do { PUSH32(esp,0); fn(); } while(0)
#define RECOMP_FLAGS_IN() ((void)0)
#define RECOMP_FLAGS_OUT() ((void)0)
#define RECOMP_RETURN() return
#define mach_absolute_time() 0
#define fo2Effect6Audit(v,ok,dst,regs,a,b) assert((ok) && (regs) && !memcmp((v)->vertices,ADDR(dst),144))
static uint32_t eax,ebx,ecx,edx,esi,edi,ebp,esp,edges;
static uint16_t _fpu_cw;
static int fo2Effect6Mode;
static double stack[64],*_st=stack+32;
static void sub_0064AD5A(void) {
    double divisor=fp_pop();
    _st[0]=fmod(_st[0],divisor);
    esp+=4;
}
''' + matrix + '\n' + effect + r'''
static uint32_t seed=0x5a03a0;
static uint32_t rnd(void) { seed=1664525u*seed+1013904223u; return seed; }
static void put(uint32_t addr,float f) { memcpy(ADDR(addr),&f,4); }
int main(void) {
    put(0x67de08,100000); put(0x67de0c,4339); put(0x67de10,3329);
    put(0x67de20,2963); put(0x67de30,7187);
    double period=12,halfTurn=(float)3.1415;
    memcpy(ADDR(0x67de18),&halfTurn,8); memcpy(ADDR(0x67de28),&period,8);
    for (unsigned i=0;i<32;i++) put(0x69bdd0+4*i,i/32.f);
    for (unsigned i=0;i<16*6*8;i++) put(0x8e4a48+4*i,(int32_t)rnd()*0x1p-31f);
    for (unsigned i=0;i<100000;i++) {
        const uint32_t atlas=rnd(), base=0x4000;
        MEM32(base+8)=0x5000;
        put(base+12,(int32_t)rnd()*0x1p-26f);
        MEM32(base+16)=i%2 ? 0xffffffffu : rnd();
        put(base+20,i%13 ? (int32_t)rnd()*0x1p-30f : 0.f);
        for (int j=0;j<3;j++) {
            put(base+36+j*4,(int32_t)rnd()*0x1p-31f);
            put(0x5000+j*4,(int32_t)rnd()*0x1p-22f);
        }
        uint32_t blue=0,color=0;
        for (int mode=0;mode<3;mode++) {
            fo2Effect6Mode=mode; edges=0; _fpu_cw=(i&3)<<10;
            esp=base; ebp=1; esi=2; edi=3; ebx=4; eax=atlas;
            uint32_t dst=0x6000+256*mode;
            MEM32(base+4)=dst;
            sub_005A03A0();
            assert(_st==stack+32 && esp==base+4 && ebp==1 && esi==2 && edi==3 && ebx==4);
            assert(eax==dst+144 && MEM32(base+4)==eax && _fpu_cw==((i&3)<<10));
            if (!mode) { blue=ecx; color=edx; }
            assert(blue==ecx && color==edx && !memcmp(ADDR(0x6000),ADDR(dst),144));
            assert(mode==2 ? !edges : edges==14);
        }
    }
    puts("100000 six-vertex effects, four rounding modes, zero mismatches");
}
'''
with tempfile.TemporaryDirectory(dir=root / 'work') as tmp:
    exe = Path(tmp) / 'effect6'
    subprocess.run(['cc', '-x', 'c', '-std=gnu11', '-O2', '-fno-strict-aliasing',
                    '-ffp-contract=off', '-Iwork/ios/include', '-Iruntime/guest',
                    '-Iruntime/sdk/include/recomp32', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-', '-o', exe], cwd=root,
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
