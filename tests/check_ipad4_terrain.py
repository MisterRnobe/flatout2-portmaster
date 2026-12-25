"""Compare the native terrain projection test with the private x87 float lift."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root/'work/gen/recomp_0021.c').read_text()
start = source.index('void sub_00562DA0(void) {')
unit = source[start:source.index('\n}',start)+2]
assert source[:start].rsplit('#define NFS_LW_T ',1)[1].startswith('float\n')
code = r'''
#include "recomp_types.h"
#include "terrain_triangle.h"
#include <assert.h>
#include <stdio.h>
#undef ADDR
#undef RECOMP_REGS_LOCALS
#undef RECOMP_ENTER
#undef RECOMP_FLAGS_OUT
#undef RECOMP_RETURN
#undef fp_push
#undef fp_pop
#undef fp_xch
#define ADDR(a) (ram+(uint32_t)(a))
#define RECOMP_REGS_LOCALS float window[32],*_st=window+16;
#define _fp_top ((int)(window+16-_st))
#define RECOMP_ENTER(x)
#define RECOMP_FLAGS_OUT()
#define RECOMP_RETURN() do {assert(_st==window+16);return;} while(0)
#define fp_push(x) do {float tmp=(x); *--_st=tmp;} while(0)
#define fp_pop() (*_st++)
#define fp_xch(i) do {float tmp=_st[i];_st[i]=_st[0];_st[0]=tmp;} while(0)
static unsigned char ram[4096] __attribute__((aligned(16)));
static uint32_t eax,ebx,ecx,edx,esi,edi,esp;
static int64_t shadow[8];
#undef g_st_i64
#define g_st_i64 shadow
''' + unit + r'''
static float rnd(void) {
    static uint32_t s=771;
    s=s*1664525u+1013904223u;
    return ((int)(s>>8)-8388608)/4194304.f;
}
int main(void) {
    unsigned hits=0;
    for(int i=0;i<100000;i++) {
        esp=2048; ecx=128; edx=256; esi=384; edi=448;
        MEM32(esp+4)=512;
        float *p=(float*)ADDR(ecx), *m=(float*)ADDR(edx), *h=(float*)ADDR(esi);
        float *hi=(float*)ADDR(edi), *lo=(float*)ADDR(512);
        for(int j=0;j<12;j++) p[j]=i%4?rnd():roundf(rnd());
        for(int j=0;j<15;j++) m[j]=i%3?rnd():0;
        if(i%3==0) m[0]=m[5]=m[10]=1;
        if(i%3==1) {
            float angle=rnd(),c=cosf(angle),s=sinf(angle);
            m[0]=m[5]=c; m[1]=s; m[4]=-s; m[10]=1;
            m[2]=m[6]=m[8]=m[9]=0;
        }
        for(int j=0;j<3;j++) {
            h[j]=i%2?fabsf(rnd()):1;
            hi[j]=i%5?2:1;
            lo[j]=-hi[j];
        }
        int native=fo2TerrainTriangle(p,m,h,hi,lo);
        sub_00562DA0();
        assert(esp==2052);
        if(native!=(int)LO8(eax)) {
            fprintf(stderr,"mismatch %d: %d vs %d\n",i,native,LO8(eax));
            return 1;
        }
        hits+=native;
    }
    printf("100000 tests, %u accepted, 0 mismatches\n",hits);
}
'''
with tempfile.TemporaryDirectory(dir=root/'work/ios/ipad4') as folder:
    exe = Path(folder)/'check'
    subprocess.run(['clang','-x','c','-O2','-ffp-contract=off','-fno-strict-aliasing',
                    '-Iwork/ios/include','-Iruntime/sdk/include/recomp32','-Iruntime/guest',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-','-o',exe],
                   cwd=root,input=code,text=True,check=True)
    subprocess.run([exe],check=True)
