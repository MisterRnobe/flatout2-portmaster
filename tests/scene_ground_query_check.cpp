#include "../runtime/guest/ground_query.h"
#include <cassert>
#include <cstring>

using Query=fo2guest::GroundQuery;
using Probe=Query::Probe;
static uint8_t bytes[4096];
static bool readGuest(uint32_t a,void* out,size_t n) {
    if (!a || a>=sizeof bytes || n>sizeof bytes-a) return false;
    std::memcpy(out,bytes+a,n);
    return true;
}
template<class T> void put(uint32_t a,T v) {
    assert(a+sizeof v<=sizeof bytes);
    std::memcpy(bytes+a,&v,sizeof v);
}

int main() {
    Probe p;
    Probe::Vertex a{{0,0,0},0,0},b{{0,0,4},65535,0},c{{4,0,0},0,65535};
    p.origin={1,2,1};
    assert(!p.intersect(a,c,b));
    assert(p.intersect(a,b,c) && p.distance==2 && p.u==.25f && p.v==.25f);
    assert(!p.intersect(a,b,c));
    auto pixel=[](uint32_t x,uint32_t y,uint8_t& v){
        v=uint8_t(0x10+x*2+y*4);
        return true;
    };
    uint16_t value;
    assert(p.sample(2,2,pixel,value) && value==0x1100);
    p.u=p.v=0;
    assert(p.sample(2,2,pixel,value) && value==0x1133);
    p.distance=12;
    assert(p.sample(2,2,pixel,value) && value==0x8899);
    assert(!p.sample(3,2,pixel,value));

    for (unsigned format=0;format<6;++format) {
        uint32_t header=(123<<13)|(17<<7)|2;
        uint64_t bits=64;
        if (format<2) {
            auto f=Query::decode(format,true,header,64ull|(324ull<<8)|(888ull<<27),0);
            assert(f.uv && f.index[0]==123 && f.index[1]==324 && f.index[2]==888);
        }
        unsigned width=format<2 ? 19 : format==4 ? 11 : format==5 ? 5 : 8;
        unsigned offset=(format==0 || format==2 ? 8 : 0)+(width==8 || width==5 ? 8 : 7);
        uint32_t base=format<2 ? 0 : 123;
        unsigned z=(1u<<(width+(format==5)))-1;
        if (format==0 || format==2) bits|=9<<8;
        bits|=(3ull|(19ull<<width)|(uint64_t(z)<<(2*width)))<<offset;
        auto f=Query::decode(format,false,header,bits,0xff);
        assert(f.uv && f.material==((format==0 || format==2) ? 9 : 17));
        assert(f.index[0]==base+3 && f.index[1]==base+19 && f.index[2]==base+z);
    }

    Query query;
    auto trace=[&] { return query.trace(readGuest,100,200,600,0,value); };
    put(104,Probe::Point{1,1.5f,1});
    put(200,Query::Index{{1,1,1},{1,1,1},{-5,-5,-5},{5,5,5},0,300,400,500});
    put(300,Query::Node{(8<<8)|32,1u});
    put(308,Query::Node{(3<<6)|35,1});
    put(316,Query::Node{0,0});
    put(400,0x0a050040u);
    put(500,Query::Packed{{0,0,0},0,0});
    put(510,Query::Packed{{0,0,4},65535,0});
    put(520,Query::Packed{{4,0,0},0,65535});
    put(600,2u);
    put(604,2u);
    put(608,4u);
    put(624,700u);
    bytes[700]=0xc4;
    assert(trace() && query.probe.hit && value==0xcc44);
    put(104,Probe::Point{1,17,1});
    assert(trace() && !query.probe.hit && value==0xffff);
    put(104,Probe::Point{1,1.5f,1});
    put(308,Query::Node{(6<<6)|35,1});
    assert(!trace());
    put(300,Query::Node{32,1});
    assert(!trace());
}
