"""Differential test against the local float-window lifted collision kernel."""
from pathlib import Path
import subprocess
import tempfile
import sys

root = Path(__file__).resolve().parents[1]
source = (root/'work/gen/recomp_0022.c').read_text()
sys.path.insert(0,str(root/'scripts'))
from ipad4_clip import adapt

depth = source.split('L_00570910:')[1].split('RECOMP_FLAGS_OUT(); esp += 4; RECOMP_RETURN();')[0]
contact = adapt(source).split('void sub_00571080(void) {')[1].split('    eax = 1; /* 0x0057207D:')[0]
contact = contact[contact.index('    Fo2Contact contact;'):]
# A silent fallback to the reference must not make the differential test pass.
contact = contact.replace('    Fo2Polygon clipped;', '    assert(fo2ClipMode==0);\n    Fo2Polygon clipped;')
body = adapt(source).split('void sub_00571080(void) {')[1].split('L_00571B83:')[0]
body = body[body.index('    Fo2Polygon clipped;'):]
code = r'''
#include "recomp_types.h"
#include "triangle_contact.h"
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
#undef RECOMP_CALL
#undef RECOMP_FLAGS_IN
#undef PUSH32
#undef POP32_VAL
#define PUSH32(sp,x) do { uint32_t val=(x); (sp)-=4; MEM32(sp)=val; } while(0)
#define POP32_VAL(sp) ({ uint32_t val=MEM32(sp); (sp)+=4; val; })
#define RECOMP_FLAGS_IN() ((void)0)
#define RECOMP_CALL(func) fp_push(liftedDepth(ram,esp-4))
static float liftedDepth(unsigned char* ram,uint32_t esp) {
    uint32_t ebp=0,esi=0,eax,ecx,edx,edi=0,ebx=0;
    uint32_t _flag_a=0,_flag_b=0,_flag_k=0,_cf=0;
    int _fpu_cmp=0,_fp_top=0;
    float stack[32],*_st=stack+16;
''' + depth.replace('0x67E148','3200') + r'''
    assert(_st==stack+15);
    return *_st;
}
#define fo2ContactAudit(...) abort()
#define fo2ClipAudit(...) abort()
static int runContact(int fo2ClipMode,Fo2Contact* result,float* tri,float* m,float* h,
                         float* world,float* object,unsigned skip,unsigned detailed) {
    uint32_t ramWords[1024]={0};
    unsigned char* ram=(unsigned char*)ramWords;
    uint32_t esp=512,ebp=2048,esi=2200,eax,ecx,edx,edi,ebx;
    uint32_t _flag_a=0,_flag_b=0,_flag_k=0,_cf=0;
    int _fpu_cmp=0,_fp_top=0;
    float stack[32],*_st=stack+16;
    memcpy(ADDR(esp+0x90),tri,48);
    memcpy(ADDR(esi),h,12);
    for(int i=0;i<3;i++) *(float*)ADDR(esp+0x70+4*i)=-h[i];
    memset(ADDR(3000),0xa5,56);
    MEM32(ebp+8)=3000;
    MEM32(ebp+12)=skip;
    MEM32(ebp+16)=123;
    MEM32(ebp+20)=2600;
    MEM32(ebp+24)=2304;
    MEM32(ebp+28)=2400;
    MEM32(ebp+32)=esi;
    MEM32(ebp+36)=detailed;
    memcpy(ADDR(2304),m,64);
    memcpy(ADDR(2400),world,64);
    memcpy(ADDR(2600),object,240);
    *(float*)ADDR(3200)=0.00002f;
    *(float*)ADDR(3204)=1.f;
''' + contact.replace('0x67DB74','3204').replace('0x67DB6C','3208') + r'''
    assert(_st==stack+16 && esp==512);
    memcpy(result,ADDR(3000),56);
    return 1;
L_00572089:
L_0057208D:
    for(int i=0;i<56;i++) assert(ram[3000+i]==0xa5);
    return 0;
}
static float rnd(void) {
    static uint32_t s=1234567;
    s=s*1664525u+1013904223u;
    return ((int)(s>>8)-8388608)/4194304.f;
}
int main(void) {
    unsigned failures=0, hits=0, ok[2]={0};
    float bad[12]={NAN},identity[16]={0},box[3]={1,1,1};
    Fo2Polygon invalid;
    assert(fo2ClipTriangle(&invalid,bad,identity,box)==-1);
    identity[0]=identity[5]=identity[10]=identity[15]=1;
    for(unsigned j=0;j<3;j++) for(int sign=-1;sign<=1;sign+=2) {
        float t[12]={0};
        for(int k=0;k<3;k++) t[4*k+j]=sign*2;
        assert(fo2ClipTriangle(&invalid,t,identity,box)==0);
        // A vertex on the plane still belongs to the box.
        t[j]=sign;
        assert(fo2ClipTriangle(&invalid,t,identity,box)>0);
        t[j]=sign*2;
        if(j<2) {
            identity[14]=NAN;
            assert(fo2ClipTriangle(&invalid,t,identity,box)==-1);
            identity[14]=0;
            box[2]=-1;
            assert(fo2ClipTriangle(&invalid,t,identity,box)==-1);
            box[2]=1;
        }
    }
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
        float world[16],object[60]={0};
        for(int j=0;j<16;j++) world[j]=rnd();
        for(int j=0;j<3;j++) {
            object[12+j]=rnd(); object[52+j]=rnd(); object[56+j]=rnd();
        }
        for(unsigned detailed=0;detailed<=1;detailed++) {
            Fo2Contact ref={0},got={0};
            int r=runContact(0,&ref,t,m,h,world,object,i%8,detailed);
            int g=runContact(4,&got,t,m,h,world,object,i%8,detailed);
#ifdef FO2_RUST_CONTACT
            Fo2Contact combined,guard;
            memset(&guard,0xa5,sizeof guard);
            combined=guard;
            int status=fo2_triangle_box_contact(&combined,t,m,world,h,object,123,i%8,detailed);
            assert(status==r && !memcmp(&combined,r?&ref:&guard,sizeof combined));
#endif
            if(r!=g || (r && memcmp(&ref,&got,56))) {
                if(failures++<5) {
                    printf("case %d detailed=%u lifted=%d native=%d",i,detailed,r,g);
                    for(int j=0;j<14;j++) if(((unsigned*)&ref)[j]!=((unsigned*)&got)[j])
                        printf(" [%d] %g/%g",j,((float*)&ref)[j],((float*)&got)[j]);
                    puts("");
                }
            }
            ok[detailed]+=r>0;
        }
        if(a!=b || (a && (memcmp(x.original,y.original,36) || memcmp(x.vertices,y.vertices,12*a)))) {
            if(failures++<4) printf("case %d lifted=%d native=%d first=%g vs %g original=%d\n",i,a,b,x.vertices[0].v[0],y.vertices[0].v[0],a&&b?memcmp(x.original,y.original,36):0);
        }
    }
    printf("100000 triangles, nonempty=%u mismatches=%u\n",hits,failures);
    printf("accepted contacts: simple=%u detailed=%u\n",ok[0],ok[1]);
    return failures!=0;
}
'''
with tempfile.TemporaryDirectory(dir=root/'work') as temp:
    exe = Path(temp)/'clip'
    objects = []
    if '--rust' in sys.argv:
        obj = Path(temp)/'contact.o'
        subprocess.run(['rustc','+nightly','--edition=2021','-O','--crate-type=lib','--emit=obj',
                        root/'runtime/guest/rust/contact.rs','-o',obj], check=True)
        objects = ['-DFO2_RUST_CONTACT','-x','none',obj]
        code = code.replace('#include "triangle_contact.h"', '#include "rust/contact.h"')
        code = code.replace('fo2ClipTriangle(', 'fo2_clip_triangle_to_box(')
        code = code.replace('fo2FinishContact(', 'fo2_compute_triangle_contact(')
    subprocess.run(['cc','-x','c','-std=gnu11','-O2','-fno-strict-aliasing','-ffp-contract=off',
                    '-Iwork/ios/include','-Iruntime/sdk/include/recomp32','-Iruntime/guest',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-',*objects,'-o',exe],
                   cwd=root, input=code, text=True, check=True)
    subprocess.run([exe],check=True)
