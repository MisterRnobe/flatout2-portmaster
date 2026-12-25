#include <stdint.h>
#ifdef HOST
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
static void host(unsigned op,const void *arg) {
    if(op==4) fputs(arg,stdout);
    else exit(0);
}
static void print(unsigned v) {printf("%u",v);}
static unsigned ticks(void) {return 0;}
#else
#include "boot.inc"
#endif
#include "flags.inc"

#ifndef HOST
extern double cos(double), atan2(double,double);
#define sqrt __builtin_sqrt
#define fabs __builtin_fabs
#endif
static unsigned char ram[0x700000] __attribute__((aligned(16)));
#define ADDR(a) (ram+(uint32_t)(a))
#define MEM32(a) (*(uint32_t*)ADDR(a))
#define F(a) (*(float*)ADDR(a))
#define HI8(a) ((uint8_t)((a)>>8))
#define PUSH32(s,v) do { uint32_t val=(v); (s)-=4; MEM32(s)=val; } while(0)
#define POP32_VAL(s) ((s)+=4,MEM32((s)-4))
#define RECOMP_REGS_LOCALS double window[32], *_st=window+16;
#define _fp_top ((int)(window+16-_st))
#define fp_push(x) do { double val=(x); *--_st=val; } while(0)
#define fp_pop() (*_st++)
#define fp_xch(i) do {double tmp=_st[i];_st[i]=_st[0];_st[0]=tmp;} while(0)
#define RECOMP_ENTER(x)
#define RECOMP_RETURN() do { if (_fp_top) errors++; return; } while(0)
#define RECOMP_FLAGS_OUT()
static int64_t g_st_i64[8];
uint32_t eax,ebx,ecx,edx,edi,esi,ebp,esp;
static volatile unsigned errors;
#include "lift.inc"
void __aeabi_memclr8(void* d,unsigned n) {for(unsigned i=0;i<n;i++) ((unsigned char*)d)[i]=0;}
void __aeabi_memclr4(void* d,unsigned n) {__aeabi_memclr8(d,n);}
void __aeabi_memclr(void* d,unsigned n) {__aeabi_memclr8(d,n);}
extern int update_tire_forces(void*,unsigned,unsigned,float,float);
__attribute__((noinline)) void rust_entry(void) {
    unsigned w=ecx;
    int active=update_tire_forces(ram,sizeof(ram),w,F(0x6d5fb0),F(0x6d5fac));
    if(active<0) ++errors;
    unsigned high=0;
    if(active) {
        high=MEM32(w+0x210)+0x2b0;
        ecx=esp-0xd0+0x78; edx=esp-0xd0+0x2c;
    } else ecx=MEM32(w+0x21c);
    float spin=F(w+0x2c);
    eax=(high&0xffff0000u)|0x3000|(spin<0?0x100:spin==0?0x4000:0);
    esp+=4;
}

enum { CAR=0x20000, M=CAR+0x1b0, W=CAR+0xaf0, B=CAR+0x1e5c, TOP=0x40000, SIZE=0x2000 };
static uint32_t seed;
static float randomUnit(void) {
    seed=1664525u*seed+1013904223u;
    return ((int)(seed>>8)-8388608)/8388608.f;
}
static void setup(unsigned i) {
    unsigned k=i%12;
    seed=i+1;
    for(unsigned j=0;j<SIZE;j+=4) MEM32(CAR+j)=0;
    for(unsigned j=0;j<3;j++) {
        F(M+20*j)=1;
        F(W-0xb0+20*j)=1;
        F(M+48+j*4)=randomUnit()*500;
        F(M+0xf0+j*4)=randomUnit()*1200;
        F(M+0x100+j*4)=randomUnit()*400;
    }
    F(0x6d5fb0)=i<12?0.01f:0.01f+randomUnit()*0.004f;
    F(0x6d5fac)=1.f/F(0x6d5fb0);
    MEM32(W+0x210)=CAR; MEM32(W+0x258)=B;
    MEM32(W+0x250)=i%4; MEM32(W+0x244)=k!=0;
    F(W+0x21c)=0.32f+randomUnit()*0.08f;
    F(W-0x80)=(i&1)?0.6f:-0.6f; F(W-0x7c)=-0.3f; F(W-0x78)=i%4<2?1.2f:-1.2f;
    F(W+0x260)=1;
    F(W+0x254)=k==1?0.01f:4500+randomUnit()*4200;
    F(W+0x224)=0.15f; F(W+0x228)=0.23f;
    F(W+0x230)=k==3?400.f:0.f; MEM32(W+4)=k!=7;
    F(W+0x28c)=1.2f; F(W+0x290)=1.8f;
    F(W+0x294)=randomUnit()*0.45f;
    F(W+0x29c)=randomUnit()*0.8f;
    F(B)=0.012f; F(B+4)=0.025f; F(B+8)=0.08f; F(B+12)=0.9f;
    F(B+16)=-80; F(B+20)=13000; F(B+28)=52000; F(B+32)=3.2f;
    F(B+40)=4; F(B+44)=160;
    F(B+48)=1.2f; F(B+52)=-0.025f; F(B+56)=1.15f; F(B+60)=-0.02f; F(B+64)=0.03f;
    F(M+0xd8)=k==5?-35.f:k==6?0.07f:k==2?40.f:16.f;
    F(M+0xd0)=k==4?8.f:k==6?0.04f:0.17f;
    F(W+0x2c)=k==3||k==8?0:k==5?-108.f:120.f;
    if(k==9) {F(W+0x25c)=0.28f;F(W+0x260)=0.96f;}
    if(k==10) {F(W+0x25c)=1;F(W+0x260)=0;}
    if(k==11) {F(W+0x2c)=300;F(M+0xd0)=-27;}
    if(i>=12) {
        F(M+0xd0)=randomUnit()*15; F(M+0xd4)=randomUnit()*5;
        F(M+0xd8)=randomUnit()*70;
        for(unsigned j=0;j<3;j++) F(M+0xe0+4*j)=randomUnit()*3;
        F(W+0x2c)=randomUnit()*280;
        F(B+4)=0.025f+randomUnit()*0.02f;
        F(B+16)=-120.f+randomUnit()*35;
        F(B+20)=13000+randomUnit()*8000;
        F(B+28)=52000+randomUnit()*21000;
        F(B+48)=1.2f+randomUnit()*0.45f;
        F(B+56)=1.15f+randomUnit()*0.5f;
        F(B+64)=randomUnit()*0.13f;
        F(W+0x290)=1.95f+randomUnit()*1.7f;
        if(i%19==0) F(W+0x29c)=randomUnit()*170;
        if(i%29==0) F(W+0x230)=0.01f;
        if(i%11==0) {F(W-0xb0)=0.96f; F(W-0xac)=0.28f;}
        if(i%5==0) {F(M)=F(M+40)=0.8f; F(M+8)=-0.6f; F(M+32)=0.6f;}
        if(i%7==0) {F(W+0x25c)=0;F(W+0x260)=0;F(W+0x264)=1;}
        if(i%8==0) {F(M+0xd8)=F(M+0xd0)=F(M+0xe0)=F(M+0xe4)=F(M+0xe8)=0;}
    }
    esp=TOP-4;ecx=W;eax=ebx=edx=esi=edi=ebp=0x12345678;
}
static unsigned saved[SIZE/4],regs[3];
void bench(void) {
#include "constants.inc"
#ifdef VERIFY
    unsigned n=65536,active=0,completed=0;
#else
    unsigned n=12;
#endif
    for(unsigned i=0;i<n;i++) for(unsigned pass=0;pass<2;pass++) {
        setup(i);
        unsigned begin=ticks();
        if(pass) rust_entry(); else sub_0044E0F0();
        unsigned elapsed=ticks()-begin;
        if(esp!=TOP || ebx!=0x12345678 || esi!=ebx || edi!=ebx || ebp!=ebx) ++errors;
        if(!pass) {regs[0]=eax;regs[1]=ecx;regs[2]=edx;}
        else if(regs[0]!=eax || regs[1]!=ecx || regs[2]!=edx) {
            host(4,"regs ");print(i);host(4," eax ");print(regs[0]);host(4,"/");print(eax);
            host(4," ecx ");print(regs[1]);host(4,"/");print(ecx);host(4," edx ");print(regs[2]);host(4,"/");print(edx);host(4,"\n");
            ++errors;
        }
        for(unsigned j=0;j<SIZE;j+=4) {
            if(!pass) saved[j/4]=MEM32(CAR+j);
            else if(saved[j/4]!=MEM32(CAR+j)) {
                if(errors<12) {
                    host(4,"case ");print(i);host(4," offset ");print(j);
                    host(4," expected ");print(saved[j/4]);host(4," got ");print(MEM32(CAR+j));host(4,"\n");
                }
                ++errors;
            }
        }
#ifndef VERIFY
        host(4," t=");print(elapsed);
#endif
#ifdef VERIFY
        if(pass) {
            active+=MEM32(W+0x244)!=0 && F(W+0x254)>0.01f;
            ++completed;
        }
#endif
        if(errors) goto done;
    }
done:
#ifdef VERIFY
    host(4,"trials=");print(completed);host(4," active=");print(active);
#endif
    host(4," errors=");print(errors);host(4,"\n");host(0x18,(void*)0x20026);
}

#ifdef HOST
int main(void) {bench();return 0;}
#endif
