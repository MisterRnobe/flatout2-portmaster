#pragma once
asm(R"(
.arm
.global _start
_start:
    movw r0, #0xf000
    movt r0, #0x43ff
    mov sp, r0
    mrc p15, 0, r0, c1, c0, 2
    orr r0, r0, #0xf00000
    mcr p15, 0, r0, c1, c0, 2
    isb
    mov r0, #0x40000000
    vmsr fpexc, r0
    bl bench
    b .
)");
static void host(unsigned op, const void* arg) {
    register unsigned r0 asm("r0")=op;
    register const void* r1 asm("r1")=arg;
    asm volatile("svc 0x123456" : "+r"(r0), "+r"(r1) :: "memory");
}
static void print(unsigned n) {
    char text[12];
    char* p=text+11;
    *p=0;
    do { *--p=char('0'+n%10); n/=10; } while(n);
    host(4,p);
}
static unsigned ticks() {
    unsigned lo,hi;
    asm volatile("isb; mrrc p15, 0, %0, %1, c14" : "=r"(lo),"=r"(hi) :: "memory");
    return lo;
}
