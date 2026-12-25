"""Run original and native sorted-effect loops against the local private lift."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'scripts'))
from ipad4_quad import adapt

source = (root / 'work/gen/recomp_0023.c').read_text()
loop = adapt(source).split('L_00595346:')[1].split('L_00595565:')[0]
code = r'''
#include "recomp_types.h"
#include <assert.h>
#include <stdio.h>
#undef ADDR
static unsigned char ram[0x900000];
#define ADDR(a) (ram+(uint32_t)(a))
#include "ipad4_quad.h"
#undef g_st_i64
#define g_st_i64 ((int64_t[8]){0})
#undef fp_push
#undef fp_pop
#undef fp_xch
#undef RECOMP_BACKEDGE
#define fp_push(x) do { double val=(x); *--_st=val; } while(0)
#define fp_pop() (*_st++)
#define fp_xch(i) do { double t=_st[i]; _st[i]=_st[0]; _st[0]=t; } while(0)
#define RECOMP_BACKEDGE() (++edges)
#define mach_absolute_time() 0
#define fo2QuadAudit(q,s,p,a,b) assert((s)>=0 && (s)==((p)!=NULL) && (!(p) || !memcmp(q,p,96)))
static unsigned run(int fo2QuadMode,unsigned count,unsigned rc,unsigned dst) {
    uint32_t eax=0x1000,esp=0,ebx=0x80,ebp=0x400,esi=12,edi=34,edx=count,ecx=2048;
    uint32_t _flag_a=0,_flag_b=0,_flag_k=0,_cf=0,edges=0;
    int _df=1;
    double stack[32],*_st=stack+16;
    uint16_t _fpu_cw=rc<<10;
    MEM32(ebp+16)=esi; MEM32(esp+0x48)=edi;
    MEM32(esp+0x14)=count; MEM32(esp+0x3c)=dst;
    MEM32(esp+12)=MEM32(esp+16)=ecx;
L_00595346:
''' + loop + r'''
    unsigned n=2048-MEM32(esp+12);
    assert(eax==0x1000+12*count && !edx && ecx==2048 && esi==12 && edi==34);
    assert(edges==count && _st==stack+16 && MEM32(esp+0x3c)==dst+96*n);
    return n;
}
static unsigned seed=595346;
static uint32_t rnd(void) { seed=1664525u*seed+1013904223u; return seed; }
static void put(unsigned addr,float x) { memcpy(ADDR(addr),&x,4); }
int main(void) {
    for(unsigned a=0x8d8258;a<0x8dfb00;a+=4) put(a,(int32_t)rnd()*0x1p-30f);
    for(unsigned i=0;i<5;i++) MEM32(0x69bd60+i*4)=rnd();
    unsigned total=0,visible=0;
    for(unsigned k=0;k<256;k++) {
        unsigned count=k%8==0 ? 2048 : 1+rnd()%500;
        for(unsigned i=0;i<count*12;i+=4) MEM32(0x1000+i)=rnd();
        for(unsigned j=0;j<3;j++) {
            put(0x8df960+8*j,(int32_t)rnd()*0x1p-24f);
            put(0x8df964+8*j,(int32_t)rnd()*0x1p-37f);
            put(0x50+4*j,k%4 ? (int32_t)rnd()*0x1p-30f : 0);
        }
        put(0x5c,(float)(k*2)-0.5f);
        MEM32(0x6c)=300;
        for(unsigned rc=0;rc<4;rc++) {
            unsigned n=run(0,count,rc,0x10000);
            assert(run(1,count,rc,0x40000)==n);
            assert(run(2,count,rc,0x70000)==n);
            assert(!memcmp(ADDR(0x10000),ADDR(0x70000),96*n));
            visible+=n;
            total+=count;
        }
    }
    assert(visible && visible<total);
    printf("quad records=%u emitted=%u errors=0\n",total,visible);
}
'''
with tempfile.TemporaryDirectory(dir=root / 'work') as tmp:
    exe = Path(tmp) / 'quad'
    subprocess.run(['cc', '-x', 'c', '-std=gnu11', '-O2', '-fno-strict-aliasing',
                    '-ffp-contract=off', '-Iwork/ios/include', '-Iruntime/guest',
                    '-Iruntime/sdk/include/recomp32', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-', '-o', exe], cwd=root,
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
