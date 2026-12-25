#pragma once
#include "triangle_box.h"
#include <mach/mach_time.h>
#include <stdio.h>

// Only force-included in the iPad collision translation unit. Set before
// starting guest threads. 0 = lifted, 1 = compare, 2 = native clip.
int fo2ClipMode = 0;
static void fo2ClipAudit(const Fo2Polygon* poly,int count,unsigned expected,
                         const void* vertices,const void* saved,
                         uint64_t begin,uint64_t middle) {
    uint64_t end=mach_absolute_time();
    static __thread unsigned calls,nonempty,errors,fallback;
    static __thread uint64_t nativeTicks,liftedTicks;
    if (count<0) ++fallback;
    else {
        int bad=(unsigned)count!=expected;
        if (!bad && count) {
            bad=memcmp(poly->original+2,saved,12) ||
                memcmp(poly->original,(const char*)saved+12,24);
            for (int i=0;i<count && !bad;i++)
                bad=memcmp(poly->vertices+i,(const char*)vertices+16*i,12)!=0;
        }
        errors+=bad;
    }
    nativeTicks+=middle-begin;
    liftedTicks+=end-middle;
    nonempty+=expected!=0;
    if (++calls==1000 || calls%50000==0) {
        fprintf(stderr,"[FO2 CLIP] calls=%u nonempty=%u errors=%u fallback=%u nativeTicks=%llu liftedTicks=%llu\n",
                calls,nonempty,errors,fallback,(unsigned long long)nativeTicks,(unsigned long long)liftedTicks);
    }
}

#include "triangle_contact.h"
// 3 = compare complete contacts, 4 = consume native contacts.
static void fo2ContactAudit(const Fo2Contact* result,int status,const void* expected,
                            int detailed,uint64_t begin,uint64_t middle) {
    uint64_t end=mach_absolute_time();
    static __thread unsigned calls,accepted,detailHits,errors,fallback;
    static __thread uint64_t nativeTicks,liftedTicks;
    unsigned previous=errors;
    if (status<0) ++fallback;
    else if (status!=(expected!=NULL) || (expected && memcmp(result,expected,sizeof *result)))
        ++errors;
    accepted+=expected!=NULL;
    detailHits+=expected!=NULL && detailed;
    nativeTicks+=middle-begin;
    liftedTicks+=end-middle;
    if (++calls==1 || calls%100000==0 || (errors!=previous && errors<=5))
        fprintf(stderr,"[FO2 CONTACT] calls=%u accepted=%u detail=%u errors=%u fallback=%u nativeTicks=%llu liftedTicks=%llu\n",
                calls,accepted,detailHits,errors,fallback,(unsigned long long)nativeTicks,(unsigned long long)liftedTicks);
}

#include "triangle_decode.h"
// 0 = lifted, 1 = compare with the lift, 2 = native decode.
int fo2DecodeMode = 0;
static void fo2DecodeAudit(const float* actual,const float* expected,int matchedScratch) {
    static __thread unsigned calls, errors;
    const int mismatch=!matchedScratch || memcmp(actual,expected,48)!=0;
    errors+=mismatch;
    if (++calls==1 || calls%100000==0 || (mismatch && errors<=5))
        fprintf(stderr,"[FO2 DECODE] calls=%u errors=%u\n",calls,errors);
}

// Independent, opt-in Forest 1 experiments. Set before guest startup.
int fo2TreeMode = 0;
int fo2ReaderMode = 0;
