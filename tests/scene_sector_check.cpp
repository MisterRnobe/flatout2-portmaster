#include "../runtime/guest/sector_query.h"
#include <cassert>

static unsigned char data[4096];
static bool readGuest(uint32_t addr,void* dest,size_t size) {
    if (!addr || addr>=sizeof data || size>sizeof data-addr) return false;
    std::memcpy(dest,data+addr,size);
    return true;
}
template<class T> void put(uint32_t addr,const T& value) {
    assert(addr+sizeof value<=sizeof data);
    std::memcpy(data+addr,&value,sizeof value);
}

int main() {
    using Query=fo2guest::SectorQuery;
    using Plan=Query::Plan;
    constexpr uint32_t world=128,cam=600,mask=800,table=900;
    Query q;
    Query::Table t{};
    t.nodes=1200; t.rows=1300; t.mapping=1400; t.offsets=1500; t.codes=1600; t.stream=1700;
    t.lo={-1,-1,-1}; t.hi={1,1,1};
    t.sectors=2; t.groups=16; t.surfaces=10;
    put(table,t);
    put(world+0x168,table);
    put(world+0x170,mask);
    put(world+0x174,16u);
    put(world+0x178,Plan::outside);
    put(t.nodes,Plan::Node{0,{32767,0,0},0.f});
    put(t.nodes+12,Plan::Node{0x8000,{},0.f});
    put(t.nodes+24,Plan::Node{0x8001,{},0.f});
    put(t.rows,std::array<int16_t,2>{0,-1});
    put(t.mapping,std::array<int16_t,10>{0,1,-1,8,9,10,11,12,9,0});
    put(t.offsets,7u);
    put(t.codes,std::array<uint16_t,3>{2,0x8001,0x8002});
    put(t.stream,std::array<uint8_t,2>{0,1});
    auto select=[&](float x,bool own=true) {
        put(cam+0x70,Plan::Point{x,0,0});
        return q.select(readGuest,world,cam,own);
    };
    auto publish=[&](bool allow=true) {
        return q.publish([&](uint32_t a,size_t n){
            return (a==mask && n==2) || (allow && a==world+0x178 && n==4);
        },[](uint32_t a,size_t){return data+a;});
    };
    assert(select(0) && q.plan.sector==0 && q.changed);
    assert(q.plan.mask==std::vector<uint8_t>({0x11,3}));
    assert(!publish(false) && data[mask]==0);
    assert(publish() && q.compare(readGuest));
    assert(select(-1) && !q.changed && q.decoded==1);
    data[mask]=0;
    assert(select(0,false) && !q.compare(readGuest));
    assert(select(1) && q.plan.sector==1 && publish());
    assert(!data[mask] && !data[mask+1]);
    assert(select(2) && q.plan.sector==Plan::outside && publish());
    assert(data[mask]==255 && data[mask+1]==255);
    put(world+0x168,0u);
    assert(select(0) && !q.changed && q.missing==1 && q.compare(readGuest));
    put(world+0x168,table);
    put(t.mapping,int16_t(16));
    assert(!select(0));
    put(t.mapping,int16_t(0));
    put(t.codes,uint16_t(0));
    std::memset(data+t.stream,255,40);
    assert(!select(0));
    t.nodes=4095;
    put(table,t);
    assert(!select(0));
}
