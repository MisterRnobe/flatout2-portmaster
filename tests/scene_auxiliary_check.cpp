#include "../runtime/guest/auxiliary_queues.h"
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
    if (a==0x67b19c && n==4) {
        float limit=5;
        std::memcpy(out,&limit,4);
        return true;
    }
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
    const void* items=nullptr;
    uint32_t count=0;
    unsigned char before[sizeof data];
    std::memcpy(before,data,sizeof data);
    assert(prepare() && aux.acquire(items,count));
    assert(items==aux.ordered.data() && count==2 && !prepare());
    assert(!aux.acquire(items,count) && !aux.complete(1));
    assert(aux.ordered==std::vector<uint32_t>({1500,1504}));
    assert(aux.partition.depths[0]==5 && aux.complete(2) && !aux.complete(2));
    assert(current==0 && !std::memcmp(data,before,sizeof data));
    assert(aux.completed==1 && aux.pairs==2 && aux.depths==2);

    // Repeated objects use their last depth, ties keep traversal order.
    aux.tree.visible={{1,0},{2,0},{3,0},{1,0}};
    aux.partition.depths={9,4,4,2};
    assert(aux.orderPartition() && aux.ordered==std::vector<uint32_t>({2,3,1,1}));
    aux.partition.depths.pop_back();
    assert(!aux.orderPartition());

    put(out+8,base+8);
    assert(prepare() && !aux.acquire(items,count));
    primary.sectors.plan.mask={2};
    assert(prepare() && aux.acquire(items,count) && count==1);
    assert(aux.ordered.front()==1504 && aux.complete(1));
    put(world+0x28,1600u);
    put(1600,Tree::Cell{2,0,box});
    auto mixed=[&]{return aux.prepare(world,cam,out,0x43000000,false) && aux.acquire(items,count);};
    assert(mixed() && !count && aux.complete(0));
    put(1600,Tree::Cell{1700|2,0,{{0,0,1.5f},{1,1,1}}});
    put(1700,Tree::Sphere{0,0,1900,0,{0,0,1.5f},0.25f,1});
    assert(mixed() && count==1 && items==aux.tree.visible.data());
    assert(aux.tree.visible[0].object==1900 && aux.complete(1));
    assert(aux.partition.depths.empty() && primary.tree.visible.empty());
    assert(aux.completed==4 && aux.pairs==4 && aux.depths==3);

    // A mixed view uses different callbacks than the primary camera.
    fo2guest::AuxiliaryQueues plan;
    constexpr uint32_t queues=2000,surface=2400,instance=2500,tree=2600;
    put(cam+0x11c,1.f);
    put(queues+16*3,std::array<uint32_t,3>{3000,3016,3032});
    put(queues+16*16,std::array<uint32_t,3>{3100,3100,3116});
    put(surface,std::array<uint32_t,3>{0x67d558,11,3200});
    put(surface+12,std::array<float,6>{0,0,10,1,1,2});
    put(3208,3u);
    put(instance+4,6u);
    put(instance+12,42u);
    put(instance+20,99u);
    put(instance+28,3300u);
    put(3340,1u);
    put(3316,3400u);
    put(3448,std::array<uint32_t,2>{3500,3508});
    put(3500,std::array<uint32_t,2>{3600,3700});
    put(3608,0x10003u);
    put(3708,3u);
    put(tree+4,std::array<uint32_t,3>{12,1,3800});
    put(tree+64,std::array<float,3>{0,0,5});
    aux.tree.visible={{surface,0},{instance,1},{tree,0},{1900,0}};
    assert(!plan.build(aux,cam,queues));
    aux.active=true;
    std::memcpy(before,data,sizeof data);
    assert(plan.build(aux,cam,queues));
    assert(!std::memcmp(before,data,sizeof data));
    const auto& records=plan.buckets[3].records;
    using Record=fo2guest::AuxiliaryQueues::Record;
    assert(plan.attempted==4 && plan.dropped==1);
    assert(records.size()==2); // Preserve order, drop the last mesh at capacity.
    assert(records[0]==(Record{3200,0,0x41033333,0}));
    assert(records[1]==(Record{3600,99,0,42}));
    assert(plan.buckets[16].records.at(0)==(Record{3800,0,0x40a00000,0xff000000}));
    put(3208,0x80000003u);
    put(3316,0u);
    put(tree+72,6.f);
    assert(plan.build(aux,cam,queues));
    assert(plan.attempted==5 && plan.dropped==1);
    assert(records.size()==1 && records[0][2]==0x413ccccd);
    assert(plan.buckets[16].records.empty());
    put(3208,20u);
    assert(!plan.build(aux,cam,queues));
    put(3208,3u);
    put(queues+16*3+8,3029u);
    assert(!plan.build(aux,cam,queues));
}
