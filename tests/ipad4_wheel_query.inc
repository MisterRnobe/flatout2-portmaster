#ifdef VERIFY_WHEEL
#include "ipad4_packed_tree.inc"
#define TRIALS 8192
#else
#define TRIALS 8
#endif

void bench(void) {
    cached[0]=((uint64_t)0x56d1c0<<32)|(uintptr_t)sub_0056D1C0;
    cached[1]=((uint64_t)0x56d330<<32)|(uintptr_t)sub_0056D330;
    unsigned hits=0,full=0,empty=0,edges=0;
    for(unsigned kind=0;kind<TRIALS;kind++) {
        unsigned mask=1,limit=LIMIT;
        scene(kind%8);
#ifdef VERIFY_WHEEL
        varyTree(kind);
        queryControl=((kind/8)%4)<<10;
        limit=1+randomWord()%64;
        if(kind%7==0) limit=1;
        if(kind%11==0) mask=0;
        if(kind%13==0) mask=9;
        if(kind%17==0) mask=8;
        MEM32(MAT+12)=(kind%13==0)?0:1;
        if(mask&8) {
            for(unsigned i=0;i<2*(1u<<(kind%5))-1;i++) MEM32(TREE+8*i)|=32;
            MEM8(DATA)|=64; MEM8(DATA+64)|=64;
        }
        if(kind%3) {
            F(BODY)=F(BODY+40)=0.8f;
            F(BODY+8)=0.6f; F(BODY+32)=-0.6f;
        }
        for(unsigned j=0;j<3;j++) {
            F(SHAPE+8+4*j)=((int)(randomWord()%65)-32)/128.f;
            F(SHAPE+20+4*j)=(1+randomWord()%320)/128.f;
        }
        if(kind%19==0) F(BODY+48)=20;
        if(kind==TRIALS-1) {
            // 16 x 80 records. Only records 961..1024 survive material filtering.
            scene(0); F(BODY+56)=0; mask=1; limit=64;
            for(unsigned j=0;j<3;j++) {
                F(SHAPE+8+4*j)=0;
                F(SHAPE+20+4*j)=1;
            }
            for(unsigned i=0;i<31;i++) {
                MEM32(TREE+8*i)=i<15 ? ((2*i+1)*8<<8)|4 : (3<<6)|7;
                MEM32(TREE+8*i+4)=i<15 ? 256|(-256u<<16) : 80|((i<27)<<7);
            }
            for(unsigned j=0;j<80;j++) MEM32(DATA+4*j)=0x06030000;
        }
#endif
        for(unsigned mode=0;mode<4;mode++) {
            terrainNative=mode; fo2ReaderMode=mode==2;
            eax=ebx=ecx=edx=esi=edi=ebp=g_backedges=0;
            esp=STACK;
            for(unsigned j=STACK-21504;j<STACK;j+=4) MEM32(j)=0;
            for(unsigned j=0;j<sizeof(expected);j+=4) MEM32(OUTPUT+j)=0xa5a5a5a5;
            MEM32(OUTPUT-4)=MEM32(OUTPUT+sizeof(expected))=0xdeadbeef;
            PUSH32(esp,mask); PUSH32(esp,limit); PUSH32(esp,OUTPUT); PUSH32(esp,MAT);
            PUSH32(esp,BODY); PUSH32(esp,SHAPE+8); PUSH32(esp,WORLD); PUSH32(esp,0);
            unsigned begin=ticks();
            sub_005630D0();
            unsigned elapsed=ticks()-begin;
            errors+=esp!=STACK || eax>limit || MEM32(OUTPUT-4)!=0xdeadbeef ||
                    MEM32(OUTPUT+sizeof(expected))!=0xdeadbeef;
            if(!mode) {
                count=eax; edges=g_backedges; hits+=count;
                full+=count==limit; empty+=!count;
                for(unsigned j=0;j<sizeof(expected);j++) expected[j]=MEM8(OUTPUT+j);
            } else {
                errors+=eax!=count || edges!=g_backedges;
                for(unsigned j=0;j<sizeof(expected);j++) errors+=expected[j]!=MEM8(OUTPUT+j);
            }
#ifdef VERIFY_WHEEL
            if(kind==TRIALS-1) errors+=eax!=64;
            if(errors) {
                host(4," kind=");print(kind);host(4," mode=");print(mode);
                host(4," n=");print(eax);host(4," expected=");print(count);
                host(4," edges=");print(g_backedges);host(4," expected=");print(edges);
                host(4," errors=");print(errors);host(4,"\n");host(0x18,(void*)0x20026);
            }
#else
            host(4," t=");print(elapsed);host(4," edges=");print(g_backedges);
            host(4," n=");print(eax);host(4," err=");print(errors);
#endif
        }
    }
#ifdef VERIFY_WHEEL
    host(4,"queries=8192");host(4," hits=");print(hits);
    host(4," full=");print(full);host(4," empty=");print(empty);host(4," errors=");print(errors);
#endif
    host(4,"\n");host(0x18,(void*)0x20026);
}
