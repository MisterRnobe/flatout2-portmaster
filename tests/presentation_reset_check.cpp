#include "frame_submission.h"
#include <cassert>
#include <cstddef>
#define RECOMP_GENERATED_CODE
#define RECOMP_LOCAL_REGS
#include "recomp_types.h"

static unsigned char bytes[4096];
ptrdiff_t g_mem_base=(ptrdiff_t)bytes;
uint32_t g_eax,g_ebx,g_ecx,g_edx,g_esp,g_esi,g_edi,g_ebp,g_cur_func;
static unsigned step;
static bool ready;

static void resource(unsigned expected) {
    assert(step++==expected);
    g_esp+=4;
}
void sub_005A6280() { resource(0); }
void sub_005ACAD0() { resource(1); }
void sub_005AECE0() { resource(2); }
int fo2_frame_reset(uint32_t settings) {
    assert(step++==3 && settings==0x8DA410);
    return ready;
}
void sub_005ABE10() { assert(g_eax==123); resource(4); }
void sub_005A6320() { resource(5); }
void sub_005ACB20() { resource(6); }
void sub_005AED50() { resource(7); }
#include "recovery.inc"

static void attempt(bool success) {
    ready=success;
    step=0;
    g_eax=123;
    g_esi=456;
    g_esp=2048;
    sub_005A6210();
    assert(g_esp==2052 && g_esi==456);
    assert(step==(success ? 8 : 4));
    assert(g_eax==(success ? 0 : 0x88760869u));
}
int main() {
    attempt(true);
    attempt(false);
    attempt(true);
}
