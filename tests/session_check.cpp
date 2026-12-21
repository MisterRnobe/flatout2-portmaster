#include "frame_submission.h"
#include <cassert>
#include <cstddef>
#define RECOMP_GENERATED_CODE
#define RECOMP_LOCAL_REGS
#include "recomp_types.h"

static unsigned char bytes[0x900000];
ptrdiff_t g_mem_base=(ptrdiff_t)bytes;
uint32_t g_eax,g_ebx,g_ecx,g_edx,g_esp,g_esi,g_edi,g_ebp,g_cur_func;
static uint32_t budget,step;
static constexpr uint32_t renderer=0x200;

uint32_t fo2_session_open(uint32_t settings) {
    assert(settings==0x8DA410 && step++==0);
    return budget;
}
void sub_005A6320() {
    assert(step++==1 && MEM32(renderer+4)==0 && MEM32(renderer+20)==384);
    g_eax=0;
    g_esp+=4;
}
void sub_005ACB70() { assert(step++==2); g_esp+=4; }
void sub_005AEC30() { assert(step++==3); g_esp+=4; }
void sub_005AC100() { assert(step++==4); g_esp+=4; }
void sub_006023ED() { assert(false); }
void fo2_session_close() {
    assert(step++==5 && MEM32(0x8DA718)==renderer && MEM32(0x8DA79C)==42);
}
static void windowCall(uint32_t address) {
    assert(step>=6 && step<10 && address==step);
    const unsigned words[]={3,1,2,1};
    g_esp+=4*words[step++-6];
}
#undef RECOMP_ICALL
#define RECOMP_ICALL(address) do { RECOMP_REGS_OUT(); windowCall(address); RECOMP_REGS_IN(); } while (0)
#include "session.inc"

int main() {
    g_esi=11;
    g_edi=22;
    g_ebx=33;
    MEM32(renderer+4)=88;
    MEM32(renderer+20)=99;
    g_eax=renderer;
    g_esp=2048;
    sub_005A6A50();
    assert(step==1 && g_eax==0x8876086Cu && g_esp==2052);
    assert(MEM32(renderer+4)==88 && MEM32(renderer+20)==99);
    assert(g_esi==11 && g_edi==22 && g_ebx==33);
    step=0;
    budget=384u<<20;
    g_eax=renderer;
    g_esp=2048;
    sub_005A6A50();
    assert(step==2 && !g_eax && g_esp==2052);
    MEM32(0x8DA718)=renderer;
    MEM32(0x8DA79C)=42;
    MEM32(0x6522AC)=6;
    MEM32(0x6522B0)=7;
    MEM32(0x6522B4)=8;
    MEM32(0x652274)=9;
    g_ecx=renderer;
    g_esp=2048;
    sub_005A60B0();
    assert(step==10 && !MEM32(0x8DA718) && !MEM32(0x8DA79C));
    assert(g_esp==2052 && g_esi==11 && g_edi==22 && g_ebx==33);
}
