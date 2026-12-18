#include "../runtime/guest/moving_index.h"
#include <cassert>
#include <limits>

using Tree=fo2scene::ViewTraversal;
static std::array<uint8_t,4096> data;
static bool writable(uint32_t a,size_t n) {
    return a && a<data.size() && n<=data.size()-a;
}
static void* address(uint32_t a,size_t n) {
    assert(writable(a,n));
    return data.data()+a;
}
static bool readGuest(uint32_t a,void* out,size_t n) {
    if (!writable(a,n)) return false;
    std::memcpy(out,data.data()+a,n);
    return true;
}
template<class T> void put(uint32_t a,T v) {
    std::memcpy(address(a,sizeof v),&v,sizeof v);
}

int main() {
    fo2guest::MovingIndex index;
    constexpr uint32_t world=128,base=256,bits=800,flag=world+0x3c;
    put(world+0x2c,base);
    put(world+0x30,bits);
    put(world+0x34,3u);
    put(flag,1u);
    // Two occupied leaves in different bytes and one newly emptied leaf.
    put(bits,uint16_t(0x8101));
    Tree::Box old{{1,2,3},{4,5,6}};
    put(base,Tree::Cell{1003,123,old});
    put(base+32,Tree::Cell{1234,0,old});
    put(base+8*32,Tree::Cell{2,777,old});
    put(base+15*32,Tree::Cell{1202,0,old});
    put(1000,Tree::Sphere{1100,0,4,0,{3,5,2},1,1});
    put(1100,Tree::Sphere{0,0,5,0,{-3,2,3},2,1});
    put(1200,Tree::Sphere{0,0,6,0,{3,4,5},1,1});
    auto before=data;
    assert(index.plan(readGuest,world) && data==before);
    assert(index.leaves.size()==3 && index.spheres==3 && index.empty==1 && index.refitted==2);
    assert(!index.compare(readGuest));
    assert(!index.publish([](uint32_t a,size_t){return a!=base+15*32+8;},address));
    assert(data==before);
    assert(index.publish(writable,address) && index.compare(readGuest));
    Tree::Box merged{{-.5f,3,3},{4.5f,3,2}};
    Tree::Box single{{3,4,5},{1,1,1}};
    assert(!std::memcmp(data.data()+base+8,&merged,sizeof merged));
    assert(!std::memcmp(data.data()+base+15*32+8,&single,sizeof single));
    assert(!std::memcmp(data.data()+base+32,before.data()+base+32,14*32));
    assert(!std::memcmp(data.data()+base,before.data()+base,8));
    assert(!data[bits] && !data[bits+1] && !data[flag]);
    before=data;
    assert(index.plan(readGuest,world) && !index.pending && index.leaves.empty());
    assert(index.publish(writable,address) && data==before);
    put(flag,1u);
    put(bits,1u);
    // At 2^24, rounding the initial upper Z bound before subtracting
    // the lower bound changes the half extent from 1 to 0.5.
    put(1000,Tree::Sphere{0,0,4,0,{16777216,0,16777216},1,1});
    assert(index.plan(readGuest,world));
    auto bounds=index.leaves.front().cell.box;
    assert(bounds.extent[0]==.5f && bounds.extent[2]==1.f);
    put(1000,1000u);
    assert(!index.plan(readGuest,world)); // cyclic sphere list
    put(1000,0u);
    put(1000+28,std::numeric_limits<float>::quiet_NaN());
    assert(!index.plan(readGuest,world));
    put(world+0x34,0u);
    assert(!index.plan(readGuest,world));
    put(world+0x34,32u);
    assert(!index.plan(readGuest,world));
}
