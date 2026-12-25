"""Exercise the actual adapted 570800 block against the original private lift."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'scripts'))
from ipad4_clip import adapt_decode

source = (root/'work/gen/recomp_0022.c').read_text()
adapted = adapt_decode(source)
assert adapted.count('fo2Last=fo2DecodeTriangle(') == 1
try:
    adapt_decode(source.replace('0x00570811:', '0x00570812:', 1))
except ValueError:
    pass
else:
    raise AssertionError('Changed lift accepted')


def loop(code):
    return code.split('void sub_00570040(void) {',1)[1].split('L_005707EA:',1)[1].split('L_00570847:',1)[0]


code = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "triangle_decode.h"
static uint8_t ram[4096] __attribute__((aligned(16)));
#define ADDR(a) (ram+(uint32_t)(a))
#define MEM32(a) (*(uint32_t*)ADDR(a))
#define MEM16(a) (*(uint16_t*)ADDR(a))
#define fp_push(x) do { *--_st=(float)(x); } while(0)
#define fp_pop() (*_st++)
#define RECOMP_YIELD_EVERY 65536u
#define RECOMP_BACKEDGE() do { if (++g_backedges>=RECOMP_YIELD_EVERY && recomp_yield_hook) { ++hooks; g_backedges=0; } } while(0)
#define CMP_NE(a,b) ((a)!=(b))
enum {FK_ADD,FK_DEC};
static unsigned g_backedges, hooks, checked;
static int recomp_yield_hook, fo2DecodeMode;
static void fo2DecodeAudit(const float* actual,const float* expected,int matched) {
    ++checked;
    assert(matched && !memcmp(actual,expected,48));
}
#define START(name) static void name(void) { \
    uint32_t esp=0,esi=1024,edi=1200,eax,edx,ecx,ebx,_flag_a,_flag_b,_flag_k,_cf; \
    float stack[4], *_st=stack+4;
#define END L_00570847: assert(_st==stack+4 && edi==0 && _flag_k==FK_DEC && _flag_a==1 && _flag_b==1 && !_cf); }
START(original)
''' + loop(source) + r'''
END
START(candidate)
''' + loop(adapted) + r'''
END
static uint32_t seed=313;
static uint32_t next(void) { return seed=seed*1664525u+1013904223u; }
int main(void) {
    unsigned char before[560], after[560];
    for(unsigned n=0;n<100000;n++) {
        memset(ram,0xa5,sizeof ram);
        for(unsigned j=0;j<3;j++) {
            uint32_t ptr=4090-6*j;
            MEM32(1204+4*j)=ptr;
            for(unsigned k=0;k<3;k++) MEM16(ptr+2*k)=next()>>16;
            // Finite scales, including signed zeros and subnormals.
            uint32_t bits=next();
            MEM32(1036+4*j)=n<2 ? n<<31 : bits&0xfeffffffu;
        }
        if(n%7==0) MEM32(1208)=MEM32(1204);
        unsigned initial=n%5==4 ? UINT32_MAX : 65532+n%5;
        recomp_yield_hook=n%2;
        g_backedges=initial;
        hooks=0;
        memcpy(before,ram,sizeof before);
        original();
        unsigned expected=g_backedges,yields=hooks;
        memcpy(after,ram,sizeof after);
        for(fo2DecodeMode=0;fo2DecodeMode<=2;fo2DecodeMode++) {
            memcpy(ram,before,sizeof before);
            g_backedges=initial;
            hooks=0;
            candidate();
            assert(hooks==yields && expected==g_backedges && !memcmp(after,ram,sizeof after));
        }
    }
    assert(checked==60000);
    printf("100000 triangles x 3 modes, %u audit comparisons, scratch and yields OK\n",checked);
}
'''
with tempfile.TemporaryDirectory(dir=root/'work') as folder:
    exe = Path(folder)/'decode'
    subprocess.run(['cc','-x','c','-std=gnu11','-O2','-fno-strict-aliasing','-ffp-contract=off',
                    '-Iruntime/guest','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-','-o',exe],input=code,cwd=root,text=True,check=True)
    subprocess.run([exe],check=True)
