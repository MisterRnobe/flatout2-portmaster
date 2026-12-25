// Alternate reproducible packed trees with 1..16 leaves. Rotate through
// all six reader formats and vary the split axis, overlap, and empty nodes.
static unsigned savedLeaves[512], savedContacts[32*14], leafCount, rawCount;
static unsigned searches, hits, leaves;
#include "ipad4_packed_tree.inc"

static void compareStage(unsigned *saved,unsigned *size,unsigned address,unsigned words) {
    if (!fo2TreeMode) {
        *size=words;
        for(unsigned j=0;j<words;j++) saved[j]=MEM32(address+4*j);
    } else {
        errors+=*size!=words;
        for(unsigned j=0;j<words;j++) errors+=saved[j]!=MEM32(address+4*j);
    }
}
static void checkLeaves(void) {
    unsigned n=MEM32(esp+0x18);
    if(!fo2TreeMode) { searches++; leaves+=n; rawCount=0; }
    if(n>16) { errors++; return; }
    compareStage(savedLeaves,&leafCount,esp+0x7e0,2*n);
}
static void checkContacts(void) {
    if(!fo2TreeMode) hits+=ebx;
    if(ebx>32) { errors++; return; }
    compareStage(savedContacts,&rawCount,MEM32(esp+0xec),14*ebx);
}

static unsigned savedRecords[256*4], recordWords;
static void checkRecords(void) {
    if(eax>256) { errors++; return; }
    compareStage(savedRecords,&recordWords,esp+0xfe0,4*eax);
}

// Compare 16-byte guest records including untouched padding. Random vertex
// addresses remain opaque to both readers and are never dereferenced.
static void verifyReaders(void) {
    scene(0);
    seed=1234567;
    unsigned expanded=0;
    for(unsigned trial=0;trial<4096;trial++) {
        unsigned count=1+randomWord()%6, limit=1+randomWord()%256;
        for(unsigned i=0;i<count;i++) {
            unsigned format=(trial+i)%6, p=TREE+8*i;
            unsigned offset=randomWord()%128;
            MEM32(p)=(offset<<9)|(format<<6)|7;
            MEM32(p+4)=(randomWord()<<8)|(randomWord()&128)|(trial<6?1:1+randomWord()%127);
        }
        MEM32(TREE+8*count)=MEM32(TREE+8*count-8);
        for(unsigned i=0;i<1280;i+=4) MEM32(DATA+i)=(randomWord()<<8)|randomWord();
        for(unsigned i=0;i<4096;i+=4) MEM32(OUTPUT+i)=MEM32(OUTPUT+4096+i)=0xa5a5a5a5;
        esp=STACK; ecx=WORLD; g_backedges=0; fo2ReaderMode=0;
        PUSH32(esp,limit); PUSH32(esp,count); PUSH32(esp,TREE); PUSH32(esp,OUTPUT);
        PUSH32(esp,0); sub_0056D3D0();
        unsigned edges=0;
        int n=expand_collision_leaves(ADDR(TREE),count,ADDR(DATA),1280,VERT,
                                      ADDR(OUTPUT+4096),limit,&edges);
        errors+=n<0 || (unsigned)n!=eax || edges!=g_backedges || esp!=STACK;
        expanded+=eax;
        for(unsigned i=0;i<4096;i+=4) errors+=MEM32(OUTPUT+i)!=MEM32(OUTPUT+4096+i);
    }
    unsigned edges=17;
    for(unsigned format=0;format<8;format++) {
        const unsigned sizes[]={15,14,10,8,10,6,0,0};
        MEM32(TREE)=(format<<6)|7;
        MEM32(TREE+4)=2;
        unsigned available=format<6?sizes[format]-1:1280;
        errors+=expand_collision_leaves(ADDR(TREE),1,ADDR(DATA),available,VERT,ADDR(OUTPUT),2,&edges)!=-1;
        errors+=edges!=17;
    }
    host(4,"reader_trials=4096 records="); print(expanded); host(4," errors="); print(errors); host(4,"\n");
    // Restore the fixture, including disabled material and body fields.
    for(unsigned i=0;i<STACK-16384;i+=4) MEM32(i)=0;
}

// The caller only copies a reduced patch back if it is strictly smaller.
// Check the temporary result even when the caller discards it.
static void checkReduction(void) {
    static unsigned saved[5*14], words;
    if(eax<1 || eax>5) { errors++; return; }
    compareStage(saved,&words,esp+0x620,14*eax);
}

// Compare ordered 56-byte records, padding beyond the result, stack and
// backedges. Each contact carries its input index even on projection ties.
static void verifyReduction(void) {
    scene(0);
    seed=123;
    unsigned coverage=0;
    for(unsigned trial=0;trial<32768;trial++) {
        unsigned n=1+trial%32,limit=1+((trial/32)%8),kind=(trial/256)%8;
        for(unsigned i=0;i<n;i++) {
            unsigned p=OUTPUT+i*56;
            for(unsigned k=0;k<3;k++) {
                float v=((int)(randomWord()%4097)-2048)*0.0625f;
                if(kind==1) v=0;
                if(kind==2) v=1.f+(randomWord()%3)*0x1p-23f;
                if(kind==3) v=(int)(randomWord()%3)-1;
                F(p+4*k)=v;
                float normal=((int)(randomWord()%4097)-2048)*0.00048828125f;
                if(kind==4) normal=k==2?(i%2?-1.f:1.f):0.f;
                if(kind==5) normal=k==0?1.f:0.f;
                if(kind==6) normal=k==1?0.f:1.f;
                if(kind==7) normal=k==0?0.00001f:(i%2?-1.f:1.f);
                F(p+12+4*k)=normal;
            }
            for(unsigned j=24;j<48;j+=4) MEM32(p+j)=randomWord();
            F(p+48)=kind==3?0.5f:((int)(randomWord()%257)-64)*0.03125f;
            MEM32(p+52)=i;
        }
        unsigned ref=OUTPUT+2048, test=OUTPUT+3072, edges=0;
        for(unsigned i=0;i<288;i+=4) MEM32(ref+i)=MEM32(test+i)=0xa5a5a5a5;
        esp=STACK; edi=OUTPUT; g_backedges=0;
        PUSH32(esp,n); PUSH32(esp,limit); PUSH32(esp,ref); PUSH32(esp,0);
        sub_0056F7D0();
        int result=reduce_contacts(ADDR(OUTPUT),n,limit,ADDR(test),&edges);
        unsigned previous=errors;
        errors+=result<1 || result>5 || eax!=(unsigned)result || edges!=g_backedges || esp!=STACK;
        for(unsigned i=0;i<288;i+=4) errors+=MEM32(ref+i)!=MEM32(test+i);
        if(errors!=previous && !previous) {
            host(4,"first mismatch trial=");print(trial);
            host(4," expected=");print(eax);host(4," actual=");print(result);
            host(4," edges=");print(g_backedges);host(4," vs ");print(edges);host(4,"\n");
        }
        coverage|=1u<<eax;
    }
    errors+=coverage!=0x3e;
    host(4,"reduction_trials=32768 errors=");print(errors);host(4,"\n");
}

static void checkBounds(void) {
    static unsigned saved[6], words;
    compareStage(saved,&words,esp+0x68,6);
}

// Use finite values with enough mantissa bits to expose reassociation.
// Clear the fixture before the subsequent identity-transform tree tests.
static void verifyBounds(void) {
    unsigned scalar=0, simd=0;
    seed=56789;
    for(unsigned t=0;t<100000;t++) {
        for(unsigned j=0;j<16;j++)
            F(BODY+4*j)=((int)randomWord()-8388608)*0x1p-22f;
        for(unsigned j=0;j<3;j++) {
            F(SHAPE+4*j)=((int)randomWord()-8388608)*0x1p-15f;
            F(SHAPE+12+4*j)=randomWord()*0x1p-18f;
        }
        if(t%8==0) F(SHAPE+12)=0.f;
        if(t%8==1) F(SHAPE+4)=-0.f;
        if(t%8==2) F(BODY+48)=-F(SHAPE)*F(BODY);
        if(t%8==3) F(SHAPE+20)=-F(SHAPE+20);
        for(unsigned j=0;j<24;j++) MEM32(OUTPUT+4*j)=0xdeadbeef;
        esp=STACK; ecx=OUTPUT+4;
        PUSH32(esp,SHAPE+12); PUSH32(esp,SHAPE); PUSH32(esp,BODY); PUSH32(esp,0);
        sub_0056D6D0();
        errors+=esp!=STACK;
        transform_box_bounds(&F(OUTPUT+36),&F(BODY),&F(SHAPE),&F(SHAPE+12));
        transform_box_bounds_simd(&F(OUTPUT+68),&F(BODY),&F(SHAPE),&F(SHAPE+12));
        unsigned a=0,b=0;
        for(unsigned j=0;j<32;j+=4) {
            a|=MEM32(OUTPUT+j)!=MEM32(OUTPUT+32+j);
            b|=MEM32(OUTPUT+j)!=MEM32(OUTPUT+64+j);
        }
        scalar+=a; simd+=b;
    }
    host(4,"bounds_trials=100000 scalar=");print(scalar);host(4," simd=");print(simd);host(4,"\n");
    for(unsigned j=0;j<64;j+=4) MEM32(BODY+j)=MEM32(SHAPE+j)=0;
}

// Exercise fractional cell boundaries, all x87 rounding directions, nonzero
// local centers, world rejection, both contact modes and nontrivial rotations.
static void verifyQueryTransforms(void) {
    unsigned previousEdges=0,previousEnd=0,total=0,early=0;
    for(unsigned trial=0;trial<4096;trial++) for(unsigned pass=0;pass<3;pass++) {
        unsigned kind=trial/4;
        unsigned before=errors;
        treeMode=pass==0?0:pass==1?10:11;
        fo2TreeMode=fo2ReaderMode=pass!=0;
        fo2DecodeMode=pass?2:0;
        fo2ClipMode=pass?4:0;
        queryControl=(trial%4)<<10;
        eax=edx=ecx=ebx=esi=edi=ebp=g_backedges=0;
        for(unsigned j=STACK-16384;j<STACK;j+=4) MEM32(j)=0;
        for(unsigned j=0;j<sizeof(expected);j++) MEM8(OUTPUT+j)=0xa5;
        MEM32(OUTPUT-4)=MEM32(OUTPUT+sizeof(expected))=0xdeadbeef;
        scene(kind%8);
        varyTree(kind);
        float c=kind%3==0?0.6f:kind%3==1?0.f:1.f;
        float s=kind%3==0?0.8f:kind%3==1?1.f:0.f;
        F(BODY)=F(BODY+40)=c;
        F(BODY+8)=s; F(BODY+32)=-s;
        F(BODY+48)+=0.03125f;
        F(BODY+52)=((int)(kind%9)-4)*0.0625f;
        F(SHAPE+8)=((int)(kind%7)-3)*0.125f;
        F(SHAPE+12)=-0.0625f;
        F(SHAPE+16)=0.25f;
        F(SHAPE+28)=0.875f;
        if(kind%13==0) F(BODY+48+4*(kind%3))=kind%2?32.f:-32.f;
        if(!pass) leafCount=rawCount=recordWords=0;
        esp=STACK;
        PUSH32(esp,kind&1); PUSH32(esp,kind%7?5:1); PUSH32(esp,MAT);
        PUSH32(esp,OUTPUT); PUSH32(esp,BODY); PUSH32(esp,WORLD); PUSH32(esp,0); PUSH32(esp,0);
        sub_00570040();
        errors+=esp!=STACK || eax>32 || ebx || esi || edi || ebp;
        errors+=MEM32(OUTPUT-4)!=0xdeadbeef || MEM32(OUTPUT+sizeof(expected))!=0xdeadbeef;
        if(!pass) {
            count=eax;
            total+=count;
            previousEnd=MEM32(STACK-16);
            for(unsigned j=0;j<sizeof(expected);j++) expected[j]=MEM8(OUTPUT+j);
        } else {
            errors+=eax!=count || MEM32(STACK-16)!=previousEnd;
            for(unsigned j=0;j<sizeof(expected);j++) errors+=expected[j]!=MEM8(OUTPUT+j);
        }
        if(pass==1) previousEdges=g_backedges;
        if(pass==2) {
            early+=g_backedges<4;
            errors+=g_backedges!=previousEdges || queryScratch.leafCount*2!=leafCount ||
                    queryScratch.recordCount*4!=recordWords || queryScratch.rawHits*14!=rawCount;
            for(unsigned j=0;j<leafCount;j++) errors+=queryScratch.leaves[j]!=savedLeaves[j];
            for(unsigned j=0;j<recordWords;j++) errors+=queryScratch.records[j]!=savedRecords[j];
        }
        if(errors!=before && !before) {
            host(4,"\nfirst mismatch trial=");print(trial);host(4," pass=");print(pass);
        }
    }
    host(4,"\ntransforms=4096 contacts=");print(total);host(4," early=");print(early);
    host(4," errors=");print(errors);
}

// Exercise the ARM SIMD path directly, including exact plane ties and repeated vertices.
static void verifyTerrainClip(void) {
    unsigned failures=0;
    for(unsigned trial=0;trial<16384;trial++) {
        float tri[12],matrix[16]={0},half[3]={1,1,1},world[16]={0};
        static float body[60];
        for(unsigned i=0;i<12;i++)
            tri[i]=trial%4 ? ((int)(randomWord()%4097)-2048)*0x1p-9f : (int)(randomWord()%5)-2;
        for(unsigned j=0;j<3;j++) {
            matrix[5*j]=world[5*j]=1;
            if(trial%4==1) {
                for(unsigned i=0;i<4;i++) matrix[4*i+j]=((int)(randomWord()%513)-256)*0x1p-8f;
            }
            if(trial%4==2) half[j]=4;
            if(trial%31==0) tri[8+j]=tri[j];
            body[52+j]=((int)(randomWord()%129)-64)*0.125f;
            body[56+j]=((int)(randomWord()%129)-64)*0.125f;
        }
        if(trial%101==0) half[2]=-1;
        if(trial%103==0) tri[9]=NAN;
        Fo2Polygon ref,got;
        int n=fo2ClipTriangle(&ref,tri,matrix,half);
        int m=fo2_clip_triangle_to_box(&got,tri,matrix,half);
        failures+=n!=m;
        if(n==m && n>0) {
            for(int j=0;j<3*n;j++) failures+=((unsigned*)ref.vertices)[j]!=((unsigned*)got.vertices)[j];
            for(int j=0;j<9;j++) failures+=((unsigned*)ref.original)[j]!=((unsigned*)got.original)[j];
        }
        for(int detailed=0;detailed<2;detailed++) {
            Fo2Contact a,b;
            int x=fo2FinishContact(&a,&ref,n,tri,world,half,body,trial,trial%8,detailed);
            int y=fo2_triangle_box_contact(&b,tri,matrix,world,half,body,trial,trial%8,detailed);
            failures+=x!=y;
            if(x==1 && y==1)
                for(unsigned j=0;j<14;j++) failures+=((unsigned*)&a)[j]!=((unsigned*)&b)[j];
        }
    }
    host(4,"\nterrain_clip_trials=16384 errors=");print(failures);
}

// Compare packed terrain against the original scalar contact kernel. The last
// vertex ends exactly at the arena boundary, including for odd guest offsets.
static void verifyPackedContacts(void) {
    static const int16_t xyz[9]={-32768,0,-8,32767,0,-8,0,0,8};
    static const float scale[3]={0x1p-16f,1,0.0625f},half[3]={1,1,1};
    static const float matrix[16]={[0]=1,[5]=1,[10]=1},body[60]={[53]=1};
    static unsigned char arena[20] __attribute__((aligned(4)));
    static unsigned char records[20] __attribute__((aligned(4)));
    static unsigned char materials[64*20];
    static Fo2Contact out[32];
    float triangle[12]={0};
    unsigned failures=0;
    const unsigned slot[3]={0,2,1};
    for(unsigned i=0;i<9;i++)
        triangle[4*slot[i/3]+i%3]=xyz[i]*scale[i%3];
    for(unsigned mode=0;mode<16;mode++) {
        unsigned offset=mode&1,bytes=offset+18,edges=0;
        unsigned char *rec=records+((mode>>1)&3);
        int detailed=mode>>3;
        // Bare-metal QEMU faults on merged misaligned stores.
        volatile unsigned char *dst=rec;
        for(unsigned j=0;j<18;j++) ((volatile unsigned char*)arena)[offset+j]=((const unsigned char*)xyz)[j];
        dst[0]=63; dst[1]=2;
        for(unsigned i=0;i<3;i++) {
            dst[4+4*i]=offset+6*i;
            dst[5+4*i]=dst[6+4*i]=dst[7+4*i]=0;
        }
        Fo2Polygon poly;
        Fo2Contact ref;
        int n=fo2ClipTriangle(&poly,triangle,matrix,half);
        int expected=fo2FinishContact(&ref,&poly,n,triangle,matrix,half,body,63,2,detailed);
        materials[63*20+12]=1;
        int hit=collect_triangle_contacts(arena,bytes,rec,1,scale,materials,matrix,matrix,half,
                                          body,detailed,out,&edges);
        failures+=expected!=1 || hit!=1 || edges!=4;
        if(hit==1 && expected==1)
            for(unsigned j=0;j<14;j++) failures+=((unsigned*)&ref)[j]!=((unsigned*)out)[j];
        failures+=collect_triangle_contacts(arena,bytes-1,rec,1,scale,materials,matrix,matrix,half,
                                             body,detailed,out,&edges)!=-1 || edges!=4;
        materials[63*20+12]=0;
        failures+=collect_triangle_contacts(arena,bytes-1,rec,1,scale,materials,matrix,matrix,half,
                                             body,detailed,out,&edges)!=0 || edges!=5;
    }
    host(4,"\npacked_contacts=16 errors=");print(failures);
}
