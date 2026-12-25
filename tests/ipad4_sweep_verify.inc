// Compare even the unconsumed components of each wheel contact.
static void verifySweep(void) {
    enum { TRI=0x50000, MOVE=0x52000, HIT=0x52100, BEST=0x52200 };
    static Fo2WheelCache cache;
    unsigned stationary=0,moving=0;
    for(unsigned i=0;i<8192;i++) {
        unsigned n=i%9==0?64:1+i%6;
        cache.valid=0;
        for(unsigned j=0;j<n;j++) {
            unsigned p=TRI+j*64;
            MEM32(p)=j+1; MEM32(p+4)=(i+j)%8;
            for(unsigned k=0;k<3;k++) {
                F(p+16+16*k)=nextValue()/2048.f;
                F(p+20+16*k)=nextValue()/8192.f;
                F(p+24+16*k)=nextValue()/2048.f;
            }
            if(i%11==0 && !j)
                for(unsigned k=0;k<3;k++) MEM32(p+32+4*k)=MEM32(p+16+4*k);
        }
        for(unsigned w=0;w<4;w++) {
            for(unsigned k=0;k<3;k++) {
                F(MOVE+4*k)=nextValue()/4096.f;
                F(MOVE+12+4*k)=nextValue()/8192.f;
            }
            if(!w) for(unsigned k=0;k<3;k++) F(MOVE+12+4*k)=0;
            else {F(MOVE+4)=0.5f; F(MOVE+16)=-1;}
            if(w==1 && i%4==0) {
                // Step across the 005639E0 squared-length cutoff.
                F(MOVE+12)=F(MOVE+20)=0;
                F(MOVE+16)=i&4 ? -0.031623f : -0.031622f;
            }
            unsigned saved[10],ok,edges,best;
            for(unsigned pass=0;pass<2;pass++) {
                for(unsigned j=0;j<10;j++) MEM32(HIT+4*j)=0xdeadbeef;
                F(BEST)=i%7==0?0.375f:1.f;
                eax=TRI; ecx=n; esp=TOP; g_backedges=0;
                PUSH32(esp,i&1); PUSH32(esp,BEST); PUSH32(esp,0x3d4ccccd);
                PUSH32(esp,MOVE); PUSH32(esp,HIT); PUSH32(esp,0);
                rustSweep=pass;
                sub_005639E0(pass?&cache:NULL);
                if(esp!=TOP) ++errors;
                if(!pass) {
                    ok=LO8(eax); edges=g_backedges; best=MEM32(BEST);
                    if(!w || (w==1 && i%8==0)) stationary+=ok; else moving+=ok;
                    for(unsigned j=0;j<10;j++) saved[j]=MEM32(HIT+4*j);
                } else {
                    unsigned bad=10;
                    for(unsigned j=0;j<10;j++) if(saved[j]!=MEM32(HIT+4*j)) {bad=j; break;}
                    if(ok!=LO8(eax) || edges!=g_backedges || best!=MEM32(BEST) || bad!=10) {
                        host(4,"i=");print(i);host(4," wheel=");print(w);
                        host(4," hit=");print(ok);host(4,"/");print(LO8(eax));
                        host(4," edges=");print(edges);host(4,"/");print(g_backedges);
                        host(4," best=");print(best);host(4,"/");print(MEM32(BEST));
                        host(4," word=");print(bad);
                        if(bad<10) {host(4," values=");print(saved[bad]);host(4,"/");print(MEM32(HIT+4*bad));}
                        host(4,"\n");host(0x18,(void*)0x20026);
                    }
                }
            }
        }
    }
    if(!stationary || !moving) ++errors;
    host(4,"stationary hits=");print(stationary);host(4," moving hits=");print(moving);host(4,"\n");
}
