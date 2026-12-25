#pragma once
#include "ipad4_quad.h"
#include <mach/mach_time.h>
#include <stdio.h>

// Set once before the guest starts. 0 = lifted, 1 = compare, 2 = native.
int fo2QuadMode = 2;
static void fo2QuadAudit(const Fo2Quad* quad,int status,const void* reference,
                         uint64_t begin,uint64_t middle) {
    const uint64_t end=mach_absolute_time();
    static __thread unsigned calls,visible,errors,fallback;
    static __thread uint64_t nativeTicks,liftedTicks;
    if (status<0) ++fallback;
    else if (status!=(reference!=NULL) || (reference && memcmp(quad,reference,sizeof *quad))) ++errors;
    visible+=reference!=NULL;
    nativeTicks+=middle-begin;
    liftedTicks+=end-middle;
    if (++calls==1000 || calls%100000==0)
        fprintf(stderr,"[FO2 QUAD] calls=%u visible=%u errors=%u fallback=%u nativeTicks=%llu liftedTicks=%llu\n",
                calls,visible,errors,fallback,(unsigned long long)nativeTicks,(unsigned long long)liftedTicks);
}
