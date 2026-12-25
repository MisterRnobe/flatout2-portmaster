static unsigned seed;
static unsigned randomWord(void) {
    seed=1664525u*seed+1013904223u;
    return seed>>8;
}

// Encode the same geometry in all six formats, using the original lifted
// readers as the oracle. Wide records use absolute indices after record 0.
static void packSide(unsigned side,unsigned format) {
    unsigned node=TREE+8+8*side, p=DATA+side*64;
    unsigned n=MEM32(node+4)&127, material=(MEM32(node+4)>>7)&63;
    MEM32(node)=(MEM32(node)&~(7u<<6))|(format<<6);
    for(unsigned j=0;j<n;j++) {
        unsigned a=9*j, b=a+3, c=a+6;
        if(format<2) {
            a+=side*64; b+=side*64; c+=side*64;
            if(!j) {
                MEM8(p++)=0;
                for(unsigned k=0;k<5;k++) MEM8(p++)=((uint64_t)b|((uint64_t)c<<19))>>(8*k);
            } else {
                if(!format) MEM8(p++)=0;
                uint64_t bits=(!format?material:0)|((uint64_t)a<<7)|((uint64_t)b<<26)|((uint64_t)c<<45);
                for(unsigned k=0;k<8;k++) MEM8(p++)=bits>>(8*k);
            }
        } else if(format<4) {
            MEM8(p++)=0;
            if(format==2) MEM8(p++)=material;
            MEM8(p++)=a; MEM8(p++)=b; MEM8(p++)=c;
        } else if(format==4) {
            uint64_t bits=(a<<7)|(b<<18)|((uint64_t)c<<29);
            for(unsigned k=0;k<5;k++) MEM8(p++)=bits>>(8*k);
        } else {
            unsigned bits=a|(b<<5)|(c<<10);
            MEM8(p++)=0; MEM8(p++)=bits; MEM8(p++)=bits>>8;
        }
    }
}

static void varyTree(unsigned kind) {
    packSide(0,kind%6);
    packSide(1,(kind/6)%6);
    seed=kind+1;
    unsigned first[2]={MEM32(TREE+8), MEM32(TREE+16)};
    unsigned second[2]={MEM32(TREE+12), MEM32(TREE+20)};
    unsigned n=1u<<(kind%5);
    F(BODY+48)=((int)(randomWord()%9)-4)*0.5f;
    F(BODY+56)=((int)(randomWord()%9)-4)*0.5f;
    for(unsigned i=0;i<2*n-1;i++) {
        unsigned p=TREE+8*i;
        if(i<n-1) {
            unsigned axis=randomWord()%3;
            int center=(int)(randomWord()%81)-40;
            int width=(int)(randomWord()%17)-4;
            MEM32(p)=((2*i+1)*8<<8)|4|axis;
            MEM32(p+4)=(uint16_t)(center+width)|((unsigned)(center-width)<<16);
        } else {
            unsigned side=randomWord()&1;
            MEM32(p)=first[side];
            MEM32(p+4)=second[side];
            if(!(randomWord()%11)) MEM32(p)&=~4u;
            if(!(randomWord()%7)) MEM32(p+4)&=~127u;
        }
    }
}

