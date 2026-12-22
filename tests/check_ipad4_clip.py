"""Differential test against the local float-window lifted collision kernel."""
from pathlib import Path
import subprocess
import tempfile
import sys

root = Path(__file__).resolve().parents[1]
source = (root/'work/gen/recomp_0022.c').read_text()
sys.path.insert(0,str(root/'scripts'))
from ipad4_clip import adapt

body = adapt(source).split('void sub_00571080(void) {')[1].split('L_00571B83:')[0]
body = body[body.index('    Fo2Polygon clipped;'):]
code = r'''
#include "recomp_types.h"
#include "triangle_box.h"
#include <stdio.h>
#include <assert.h>
#undef ADDR
#define ADDR(a) (ram+(uint32_t)(a))
#undef fp_push
#undef fp_pop
#undef fp_xch
#undef RECOMP_BACKEDGE
#define RECOMP_BACKEDGE() ((void)0)
#define fp_push(x) do { float val=(x); *--_st=val; } while(0)
#define fp_pop() (*_st++)
#define fp_xch(i) do { float tmp=_st[i]; _st[i]=_st[0]; _st[0]=tmp; } while(0)
#define mach_absolute_time() 0
static int runClip(Fo2Polygon* poly,float* tri,float* m,float* h,int fo2ClipMode) {
    uint32_t ramWords[1024]={0};
    unsigned char* ram=(unsigned char*)ramWords;
    uint32_t esp=0,ebp=2048,esi=2200,eax,ecx,edx,edi,ebx;
    uint32_t _flag_a=0,_flag_b=0,_flag_k=0,_cf=0;
    int _fpu_cmp=0,_fp_top=0;
    float stack[32],*_st=stack+16;
    memcpy(ADDR(0x90),tri,48);
    memcpy(ADDR(esi),h,12);
    for(int i=0;i<3;i++) *(float*)ADDR(0x70+4*i)=-h[i];
    MEM32(ebp+0x18)=2304;
    MEM32(ebp+0x20)=esi;
    memcpy(ADDR(2304),m,64);
''' + body + r'''
L_00571B83:
    assert(_st==stack+16 && esi==2200);
    unsigned count=MEM32(0x40);
    assert(count<=10);
    for(unsigned i=0;i<count;i++) memcpy(&poly->vertices[i],ADDR(ebx+16*i),12);
    memcpy(poly->original,ADDR(0x128),24);
    memcpy(poly->original+2,ADDR(0x11c),12);
    return count;
L_00572089:
L_0057208D:
    return 0;
}
static float rnd(void) {
    static uint32_t s=1234567;
    s=s*1664525u+1013904223u;
    return ((int)(s>>8)-8388608)/4194304.f;
}
int main(void) {
    unsigned failures=0, hits=0;
    float bad[12]={NAN},identity[16]={0},box[3]={1,1,1};
    Fo2Polygon invalid;
    assert(fo2ClipTriangle(&invalid,bad,identity,box)==-1);
    for(int i=0;i<100000;i++) {
        float t[12],m[16]={0},h[3]={1,1,1};
        m[0]=m[5]=m[10]=m[15]=1;
        for(int j=0;j<12;j++) t[j]=i%4 ? rnd() : roundf(rnd());
        if(i%3==0) for(int j=0;j<15;j++) m[j]=rnd();
        if(i%5==0) for(int j=0;j<3;j++) h[j]=fabsf(rnd());
        if(i%17==0) memcpy(t+4,t,12);
        Fo2Polygon x={0},y={0};
        int a=runClip(&x,t,m,h,0),b=runClip(&y,t,m,h,2);
        hits+=a>0;
        if(a!=b || (a && (memcmp(x.original,y.original,36) || memcmp(x.vertices,y.vertices,12*a)))) {
            if(failures++<4) printf("case %d lifted=%d native=%d first=%g vs %g original=%d\n",i,a,b,x.vertices[0].v[0],y.vertices[0].v[0],a&&b?memcmp(x.original,y.original,36):0);
        }
    }
    printf("100000 triangles, nonempty=%u mismatches=%u\n",hits,failures);
    return failures!=0;
}
'''
with tempfile.TemporaryDirectory(dir=root/'work') as temp:
    exe = Path(temp)/'clip'
    subprocess.run(['cc','-x','c','-std=gnu11','-O2','-fno-strict-aliasing','-ffp-contract=off',
                    '-Iwork/ios/include','-Iruntime/sdk/include/recomp32','-Iruntime/guest',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-','-o',exe],
                   cwd=root, input=code, text=True, check=True)
    subprocess.run([exe],check=True)
