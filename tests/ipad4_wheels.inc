// Synthetic guest state at the 42B440 -> 42BCC0 boundary.
enum { CAR=0x20000, SIZE=0x3000, ENV=0x24000, TOP=0x40000 };
static uint8_t expected[SIZE] __attribute__((aligned(4)));
static void setupCar(unsigned kind) {
#include "constants.inc"
    for(unsigned i=0;i<SIZE;i+=4) MEM32(CAR+i)=0;
    for(unsigned i=TOP-0x9000;i<TOP;i+=4) MEM32(i)=0;
    MEM32(0x8da758)=ENV;
    MEM32(ENV+0x24)=WORLD;
    MEM32(ENV+0x1b4+12)=1;
    for(unsigned a=0;a<3;a++) {
        F(CAR+0x1b0+20*a)=1;
        F(WORLD+4*a)=16;
        F(WORLD+12+4*a)=1.f/16;
        MEM32(WORLD+24+4*a)=-256;
        MEM32(WORLD+36+4*a)=256;
    }
    // Put the sphere just within the edge radius on the two edge cases.
    if(kind==3 || kind==4) F(CAR+0x1b0+48)=1.f/32;
    F(CAR+0x1db4)=1;
    F(CAR+0x1e08)=0.01f;
    F(CAR+0x1e0c)=100;
    for(unsigned w=0;w<4;++w) {
        unsigned q=CAR+0xcf8+w*0x3a0, s=CAR+0x18ac+w*64;
        F(q-4)=(w&1)?0.5f:-0.5f;
        F(q)=0;
        F(q+4)=(w&2)?0.5f:-0.5f;
        F(q+20)=kind==5?0.01f:0.25f;
        F(q+32)=25;
        F(q-0x284)=-0.8f;
        F(s-32)=5000;
        F(s-28)=F(s-24)=100;
        F(s-20)=0.6f;
        F(s-16)=0.05f;
        F(s-12)=kind==5?0.01f:0.75f;
        F(s-8)=0.6f;
    }
    MEM32(WORLD+52)=TREE;
    MEM32(WORLD+56)=DATA;
    MEM32(WORLD+60)=VERT;
    MEM32(TREE)=(8<<8)|4;
    MEM32(TREE+4)=8|(-8u<<16);
    for(unsigned side=0;side<2;side++) {
        unsigned n=kind==1?1:4;
        MEM32(TREE+8+8*side)=(side*64<<9)|(3<<6)|7;
        MEM32(TREE+12+8*side)=n|((side*64)<<13);
        for(unsigned j=0;j<n;j++) {
            unsigned base=9*j, p=DATA+side*64+j*4;
            MEM32(p)=(kind==4?7u:0u)|(base<<8)|((base+3)<<16)|((base+6)<<24);
            int x=side?8:-8, z=j%2?8:-8;
            for(unsigned k=0;k<3;k++) {
                unsigned v=VERT+side*128+2*base+6*k;
                MEM16(v)=x-2+(k==2?8:0)+((kind==3 || kind==4)?3:0);
                MEM16(v+2)=kind==0?64:kind==5?0:-8-(int)(j/2)+(kind==6 && k==2?2:0);
                MEM16(v+4)=z-2+(k==1?8:0);
            }
        }
    }
}
#ifdef VERIFY_WHEELS
static float nextValue(void) {
    static uint32_t seed=5291;
    seed=1664525u*seed+1013904223u;
    return ((int)(seed>>8)-8388608)/4096.f;
}
#ifdef FO2_RUST_SWEEP
#include "ipad4_sweep_verify.inc"
#endif
void bench(void) {
#include "constants.inc"
    for(unsigned i=0;i<100000;i++) {
        esp=TOP-4; eax=BODY; esi=BODY+16; edx=BODY+32; ecx=BODY+48;
        float* p=(float*)ADDR(BODY);
        for(unsigned j=0;j<16;j++) p[j]=nextValue();
        for(unsigned j=0;j<3;j++) {
            if(i%8==0) p[4+j]=p[j];
            if(i%8==1) p[12+j]=p[8+j];
            if(i%8==2) p[12+j]=(p[j]+p[4+j])*0.5f;
            if(i%8==3) p[12+j]=(p[j]+p[4+j]+p[8+j])/3.f;
        }
        unsigned edges=0;
        int native=fo2WheelFace(p,p+4,p+8,p+12,&edges);
        g_backedges=0;
        sub_005291D0();
        if (native!=LO8(eax) || edges!=g_backedges || esp!=TOP) ++errors;
    }
    for(unsigned i=0;i<100000;i++) {
        float* edge=(float*)ADDR(BODY), *sweep=edge+8;
        float* out=edge+16, *best=edge+20;
        for(unsigned j=0;j<6;j++) {
            edge[j]=nextValue()/1024.f;
            sweep[j]=nextValue()/1024.f;
        }
        if(i%5==0) for(unsigned j=3;j<6;j++) edge[j]=sweep[j];
        if(i%7==0) for(unsigned j=3;j<6;j++) edge[j]=0;
        if(i%3==0) for(unsigned j=0;j<3;j++)
            sweep[j]=edge[j]+0.5f*(edge[j+3]-sweep[j+3]);
        float radius=i%2 ? 0.05f:0.25f;
        float limit=*best=1.f, hit[3];
        for(unsigned j=0;j<3;j++) hit[j]=out[j]=99.f;
        int native=fo2WheelEdge(edge,sweep,radius,&limit,hit);
        esp=TOP-8; ecx=BODY; edx=BODY+32; edi=BODY+80; esi=BODY+64;
        F(esp+4)=radius;
        sub_005298B0();
        if (native!=LO8(eax) || esp!=TOP-4 || *(uint32_t*)&limit!=MEM32(BODY+80)) ++errors;
        for(unsigned j=0;j<3;j++) if (((uint32_t*)hit)[j]!=MEM32(BODY+64+4*j)) ++errors;
    }
    cached[0]=((uint64_t)0x56d1c0<<32)|(uintptr_t)sub_0056D1C0;
    cached[1]=((uint64_t)0x56d330<<32)|(uintptr_t)sub_0056D330;
    unsigned fixtureErrors=0;
#ifdef FO2_RUST_SWEEP
    verifySweep();
    const unsigned passes=5;
#else
    const unsigned passes=2;
#endif
    static unsigned referenceBox[6], referenceList[1024];
    const unsigned list=(TOP-4-0x1128+63)&~63u;
    for(unsigned i=0;i<4096;i++) {
        unsigned referenceEdges=0, refEax=0, refEcx=0, refEdx=0;
        for(unsigned pass=0;pass<passes;pass++) {
            setupCar(2+i%5);
            // Vary the wheel strokes independently, including mixed sweep paths.
            for(unsigned w=0;w<4;++w) {
                unsigned q=CAR+0xcf8+w*0x3a0, s=CAR+0x18ac+w*64;
                F(q+20)=((i+w)%9==0)?0.01f:0.25f;
                F(s-12)=((i+w)%9==0)?0.01f:0.5f+((i*3+w*7)%17)/32.f;
                F(q-4)+=((int)((i+w)%11)-5)/32.f;
            }
            for(unsigned side=0;side<2;side++) for(unsigned j=0;j<4;j++) {
                unsigned p=DATA+side*64+j*4;
                MEM8(p)=(i+j)%8;
                if((i+j)%5==0) {
                    unsigned char tmp=MEM8(p+2);
                    MEM8(p+2)=MEM8(p+3); MEM8(p+3)=tmp;
                }
                for(unsigned k=0;k<3;k++) {
                    unsigned v=VERT+side*128+18*j+6*k;
                    MEM16(v+2)=-5-(int)((i+3*j+k*7)%9);
                }
            }
            if(i>=512) {
                // Independent compression, rebound, anti-roll and hard stops.
                unsigned seed=i;
                for(unsigned w=0;w<4;w++) {
                    unsigned q=CAR+0xcf8+w*0x3a0, s=CAR+0x18ac+w*64;
                    seed=1664525u*seed+1013904223u;
                    MEM32(q-8)=seed>>31;
                    F(q)=((int)(seed%41)-20)*0.0043f;
                    F(q-0x284)=-0.018f*(seed%60);
                    F(q+32)=5.1f+(seed%58);
                    F(s-32)=2100+(seed%6100);
                    F(s-28)=44.1f; F(s-24)=215.7f;
                    F(s-8)=(seed%70)*0.0105f;
                    F(s-4)=((int)(seed%129)-64)*0.102f;
                    F(s)=0.217f; F(s+4)=8700;
                    F(s-16)=i%5==1?0.435f:0.06f;
                }
                F(CAR+0x1d4c)=777.75f; F(CAR+0x1d90)=125.4f;
                F(CAR+0x1db0)=0.12f; F(CAR+0x1dc4)=0.08f;
                F(CAR+0x1db4)=0.6f+(i%17)*0.03f;
                if(i%2) {
                    unsigned m=CAR+0x1b0;
                    F(m)=F(m+20)=0.96f; F(m+4)=0.28f; F(m+16)=-0.28f;
                    F(m+52)=((int)(i%11)-5)*0.025f;
                    F(m+56)=0.013f;
                }
                for(unsigned side=0;side<2;side++) {
                    unsigned id=1+(i+side)%63;
                    MEM32(TREE+12+8*side)|=id<<7;
                    MEM32(ENV+0x1b4+20*id+12)=i%13!=0;
                    MEM32(ENV+0x6b4+68*id)=1+id%7;
                }
            }
            terrainNative=wheelFaceNative=wheelEdgeNative=wheelPlanes=pass!=0;
#ifdef FO2_RUST_SWEEP
            rustQuery=pass>=2;
            rustSweep=pass>=3;
            rustSuspension=pass==4;
#endif
            eax=ebx=ecx=edx=esi=ebp=g_backedges=0;
            edi=CAR;
            esp=TOP;
            PUSH32(esp,0);
            sub_0042BCC0();
            if(esp!=TOP || edi!=CAR || ebx || esi || ebp) ++fixtureErrors;
            if(!pass) {refEax=eax;refEcx=ecx;refEdx=edx;}
            else if(refEax!=eax || refEcx!=ecx || refEdx!=edx) ++fixtureErrors;
            for(unsigned j=0;j<6;j++) {
                unsigned v=MEM32(TOP-4-0x74+4*j);
                if(!pass) referenceBox[j]=v;
                else fixtureErrors+=referenceBox[j]!=v;
            }
            for(unsigned j=0;j<1024;j++) {
                unsigned v=MEM32(list+4*j);
                if(!pass) referenceList[j]=v;
                else fixtureErrors+=referenceList[j]!=v;
            }
            if(!pass) referenceEdges=g_backedges;
            else if(referenceEdges!=g_backedges) ++fixtureErrors;
            for(unsigned j=0;j<SIZE;j++) {
                if(!pass) expected[j]=MEM8(CAR+j);
                else if(expected[j]!=MEM8(CAR+j)) {
                    if(!fixtureErrors) {
                        host(4,"case=");print(i);host(4," pass=");print(pass);
                        host(4," offset=");print(j);
                        host(4," expected=");print(*(unsigned*)(expected+(j&~3u)));
                        host(4," got=");print(MEM32(CAR+(j&~3u)));host(4,"\n");
                    }
                    ++fixtureErrors;
                }
            }
        }
    }
    host(4,"fixture errors="); print(fixtureErrors);
    host(4," kernel errors="); print(errors);
    host(4,"\n"); host(0x18,(void*)0x20026);
}
#else
void bench(void) {
    cached[0]=((uint64_t)0x56d1c0<<32)|(uintptr_t)sub_0056D1C0;
    cached[1]=((uint64_t)0x56d330<<32)|(uintptr_t)sub_0056D330;
    for(unsigned kind=0;kind<7;kind++) {
        setupCar(kind);
        eax=ebx=ecx=edx=esi=ebp=g_backedges=0;
        edi=CAR;
        esp=TOP;
        PUSH32(esp,0);
        unsigned begin=ticks();
        sub_0042BCC0();
        unsigned elapsed=ticks()-begin;
        unsigned mask=0;
        for(unsigned w=0;w<4;w++) mask|=MEM32(CAR+0xcf8+0x3c+w*0x3a0)<<w;
        // Export the complete synthetic object for cross-build equality checks.
        static char hex[2*SIZE+1];
        for(unsigned i=0;i<SIZE;i++) {
            unsigned byte=MEM8(CAR+i);
            hex[2*i]="0123456789abcdef"[byte>>4];
            hex[2*i+1]="0123456789abcdef"[byte&15];
        }
        host(4," state="); host(4,hex);
        host(4," t="); print(elapsed); host(4," edges="); print(g_backedges);
        host(4," mask="); print(mask); host(4," err="); print(errors+(esp!=TOP));
    }
    host(4,"\n"); host(0x18,(void*)0x20026);
}

#endif
