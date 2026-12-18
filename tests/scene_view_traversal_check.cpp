#include "../runtime/guest/scene_visibility.h"
#include <cassert>

using Tree=fo2scene::ViewTraversal;
static unsigned char data[4096];
static bool readGuest(uint32_t a,void* out,size_t n) {
    if (!a || a>=sizeof data || n>sizeof data-a) return false;
    std::memcpy(out,data+a,n);
    return true;
}
template<class T> void put(uint32_t a,T v) {
    assert(a+sizeof v<=sizeof data);
    std::memcpy(data+a,&v,sizeof v);
}
int main() {
    fo2guest::SceneVisibility v;
    constexpr uint32_t world=128,descriptor=32,base=3000;
    put(descriptor,base);
    put(descriptor+4,base);
    put(descriptor+8,base+32);
    for (unsigned i=0;i<6;++i) {
        v.camera.planes[i]={1,0,0,i?100.f:0.f};
        v.camera.absolute[i]={1,0,0,0};
    }
    put(world+0x170,600u);
    put(world+0x174,64u);
    put(604,1u<<31);
    assert(v.sectors.select(readGuest,world,0,true));
    put(world+0x15c,700u);
    Tree::Box box{{0,0,0},{10,1,1}};
    put(700,Tree::Branch{box,800,0});
    put(800,Tree::Branch{box,900,2});
    put(832,Tree::Branch{box,964,2});
    put(900,Tree::Surface{box,0,40});
    put(932,Tree::Surface{{{-1,0,0},{1,0,0}},63,41});
    put(964,Tree::Surface{{{-2,0,0},{1,0,0}},63,42});
    put(996,Tree::Surface{{{2,0,0},{1,0,0}},63,43});
    assert(v.start(readGuest,world,descriptor,false));
    using Flags=fo2guest::SceneVisibility::Flags;
    Flags flags;
    put(2004,1u);
    put(2000+0x110,2400u);
    put(2400,0x0080ff01u);
    assert(v.flags(2000,flags) && flags.dirty && flags.value==0x80ff0001u);
    put(2004,6u);
    put(2000+0x18,2410u);
    put(2410,0x00123400u);
    assert(v.flags(2000,flags) && !flags.dirty && flags.value==0x12340001u);
    put(2000+0x18,4095u);
    assert(!v.flags(2000,flags));
    put(2000+0x18,0u);
    assert(v.flags(2000,flags) && !flags.source);
    assert(v.split==2 && v.tree.masked==1);
    // Refresh the dynamic index between the two traversals.
    put(world+0x28,1100u);
    put(1100,Tree::Cell{1201,0,box});
    put(1200,Tree::Cell{1403,0,box});
    put(1232,Tree::Cell{2,0,box});
    put(1264,Tree::Cell{2,0,box});
    put(1296,Tree::Cell{1502,0,box});
    put(1400,Tree::Sphere{1450,0,44,0,{1,0,0},1,1}); // exact size cutoff
    put(1450,Tree::Sphere{0,0,45,0,{1,0,0},1,2});
    put(1500,Tree::Sphere{0,0,46,0,{2,0,0},1,3});
    assert(v.updated(world,1.f));
    put(base,Tree::Pair{41,1});
    put(base+8,Tree::Pair{43,0});
    put(base+16,Tree::Pair{45,1});
    put(base+24,Tree::Pair{46,0});
    put(descriptor,base+32);
    assert(v.compare() && v.mismatches==0 && v.compared==1);
    put(descriptor,base);
    put(descriptor+8,base+24);
    assert(v.start(readGuest,world,descriptor,true) && !v.updated(world,1.f));
    v.sectors.plan.mask.resize(7);
    assert(!v.start(readGuest,world,descriptor,true));
    put(world+0x15c,0u);
    assert(v.start(readGuest,world,descriptor,true));
    put(1400,1400u);
    assert(!v.updated(world,1.f)); // cycle of size-culled spheres
}
