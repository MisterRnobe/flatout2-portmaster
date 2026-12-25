#pragma once
#include "ipad4_effect6.h"
#include <mach/mach_time.h>
#include <stdio.h>

// 0 = lifted, 1 = compare with the original while rendering it, 2 = native.
int fo2Effect6Mode=2;
static void fo2Effect6Audit(const Fo2Effect6* result,int ok,uint32_t dst,int regs,
                            uint64_t start,uint64_t middle) {
    const uint64_t end=mach_absolute_time();
    static __thread unsigned calls,errors,registers,fallback;
    static __thread uint64_t nativeTicks,liftedTicks;
    if (!ok) ++fallback;
    else {
        errors+=memcmp(result->vertices,(const void*)ADDR(dst),144)!=0;
        registers+=!regs;
    }
    nativeTicks+=middle-start;
    liftedTicks+=end-middle;
    if (++calls==1 || calls==100 || calls%10000==0)
        fprintf(stderr,"[FO2 EFFECT6] calls=%u errors=%u registers=%u fallback=%u nativeTicks=%llu liftedTicks=%llu\n",
                calls,errors,registers,fallback,(unsigned long long)nativeTicks,(unsigned long long)liftedTicks);
}
