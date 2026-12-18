#include "../runtime/guest/auxiliary_view.h"
#include <cassert>

static unsigned char data[4096];
static uint32_t current;
static bool valid(uint32_t a,size_t n) {
    return (a==0x8d8180 && n==4) || (a && a<sizeof data && n<=sizeof data-a);
}
static void* address(uint32_t a,size_t n) {
    assert(valid(a,n));
    return a==0x8d8180 ? (void*)&current : data+a;
}
static bool reader(uint32_t a,void* out,size_t n) {
    if (!valid(a,n)) return false;
    std::memcpy(out,address(a,n),n);
    return true;
}
template<class T> void put(uint32_t a,const T& t) { std::memcpy(address(a,sizeof t),&t,sizeof t); }

int main() {
    fo2guest::SceneVisibility primary;
    primary.read=reader;
    fo2guest::AuxiliaryView aux(primary);
    using Tree=fo2scene::ViewTraversal;
    constexpr uint32_t world=128,cam=600,out=1000,base=1100;
    put(cam+0x80,fo2scene::identity);
    put(cam+0xf0,fo2scene::ViewCamera::Lens{-1,1,-1,1,1,2,0});
    put(out,std::array<uint32_t,3>{base,base,base+16});
    put(world+0x130,1200u);
    put(world+0x134,1300u);
    put(world+0x140,std::array<float,6>{-5,-5,0,5,5,20});
    put(1200,std::array<uint32_t,3>{0,3,35});
    Tree::Box box{{0,0,5},{1,1,1}};
    put(1300,Tree::Surface{box,0,1500});
    put(1332,Tree::Surface{box,1,1504});
    primary.sectors.world=world;
    primary.sectors.plan.mask={3};
    auto prepare=[&]{return aux.prepare(world,cam,out,0x41200000,true);}; // far plane 10
    assert(prepare());
    assert(!aux.publish([](uint32_t a,size_t n){return a!=1504 && valid(a,n);},address));
    assert(current==0);
    assert(prepare() && aux.publish(valid,address));
    assert(current==out && aux.pairs==2 && aux.depths==2);
    assert(aux.tree.visible[0].object==1500 && aux.tree.visible[1].object==1504);
    assert(aux.partition.depths[0]==5);
    assert(!std::memcmp(data+base,aux.tree.visible.data(),16));
    assert(!std::memcmp(data+1500,aux.partition.depths.data(),8));
    put(out,base);
    put(out+8,base+8);
    assert(prepare() && !aux.publish(valid,address));
    primary.sectors.plan.mask={2};
    assert(prepare() && aux.publish(valid,address));
    assert(aux.tree.visible.size()==1 && aux.tree.visible[0].object==1504);
    put(out,base);
    put(world+0x28,1600u);
    put(1600,Tree::Cell{2,0,box});
    assert(aux.prepare(world,cam,out,0x43000000,false) && aux.publish(valid,address));
    assert(aux.tree.visible.empty() && aux.partition.depths.empty() && primary.tree.visible.empty());
}
