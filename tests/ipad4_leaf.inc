static unsigned seed=0x562bb0;
static unsigned leafRandom(void) { return seed=1664525u*seed+1013904223u; }
static float leafSigned(void) { return (int32_t)leafRandom()*0x1p-31f; }

static void verifyLeaf(void) {
    int32_t *lo=(int32_t*)ADDR(WORLD), *hi=lo+3;
    float *scale=(float*)ADDR(WORLD+24),*basis=(float*)ADDR(BODY),*bounds=basis+16;
#ifdef FO2_RUST_LEAF
    unsigned rustErrors=0,simdErrors=0;
#endif
    unsigned hits=0,scalarErrors=0,neonErrors=0;
    for (unsigned n=0;n<100000;n++) {
        for (unsigned i=0;i<16;++i) {
            basis[i]=leafSigned();
            bounds[i]=__builtin_fabsf(basis[i]);
        }
        for (unsigned i=0;i<3;++i) {
            lo[i]=(int)(leafRandom()%4096)-2048;
            hi[i]=lo[i]+(int)(leafRandom()%4096);
            scale[i]=(leafRandom()%1000+1)*0.00001f;
            if (n%4==0) {
                for (unsigned j=0;j<3;j++)
                    basis[4*i+j]=bounds[4*i+j]=(i==j);
                lo[i]=hi[i]=0;
                basis[12+i]=bounds[12+i]=1;
            }
        }
        if (n%4==0) MEM32(BODY+48+4*(n%3))+=(n%8==0);
        esp=STACK; eax=WORLD+24; esi=WORLD; edx=WORLD+12;
        PUSH32(esp,BODY+64); PUSH32(esp,BODY); PUSH32(esp,0);
        sub_00562BB0();
        hits+=eax;
        scalarErrors+=fo2LeafScalar(lo,hi,scale,basis,bounds)!=eax;
        neonErrors+=fo2LeafNeon(lo,hi,scale,basis,bounds)!=eax;
#ifdef FO2_RUST_LEAF
        rustErrors+=fo2_leaf_rust(lo,hi,scale,basis,bounds)!=eax;
        simdErrors+=fo2_leaf_rust_simd(lo,hi,scale,basis,bounds)!=eax;
#endif
        errors+=esp!=STACK-8;
    }
#ifdef FO2_RUST_LEAF
    host(4,"rust="); print(rustErrors); host(4," simd="); print(simdErrors); host(4," ");
#endif
    host(4,"hits="); print(hits); host(4," scalar="); print(scalarErrors);
    host(4," neon="); print(neonErrors); host(4," errors="); print(errors);
    host(4,"\n"); host(0x18,(void*)0x20026);
}
