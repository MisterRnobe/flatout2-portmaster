#include "../runtime/scene/static_batch.h"
#include <cassert>

using namespace fo2scene;

int main() {
    auto vb=std::make_shared<Resource>();
    vb->bytes.resize(256*24);
    std::vector<Item> items;
    std::vector<uint16_t> result;
    for (unsigned n : {3,4,5,6}) {
        Item item{};
        item.vertex=vb;
        auto ib=std::make_shared<Resource>();
        item.index=ib;
        auto& m=item.mesh;
        m.vertices=n;
        m.world=identity;
        m.minimum=item.resolvedFirst=n*10;
        m.stride=24;
        m.uvOffset=16;
        m.strip=true;
        m.triangles=n-2;
        m.start=1;
        ib->bytes.resize((n+1)*2);
        for (unsigned j=0;j<n;++j) {
            uint16_t index=m.minimum+j;
            std::memcpy(ib->bytes.data()+2*(j+1),&index,2);
        }
        items.push_back(item);
    }
    auto build=[](const auto& source,size_t begin,auto& out) {
        auto run=staticRun(source,begin);
        out.clear();
        if (run.length>1) assembleIndices(source,begin,run,out);
        return run.length;
    };
    assert(build(items,0,result)==4);
    // Expand with alternating winding, ignoring degenerate connectors.
    std::vector<uint16_t> triangles;
    for (size_t i=0;i+2<result.size();++i) {
        auto a=result[i],b=result[i+1],c=result[i+2];
        if (a==b || b==c || a==c) continue;
        if (i&1) std::swap(a,b);
        triangles.insert(triangles.end(),{a,b,c});
    }
    assert((triangles==std::vector<uint16_t>{
        30,31,32, 40,41,42,42,41,43, 50,51,52,52,51,53,52,53,54,
        60,61,62,62,61,63,62,63,64,64,63,65}));
    auto boundary=[&](auto change) {
        auto copy=items;
        change(copy[2]);
        assert(build(copy,0,result)==2);
        assert(build(copy,1,result)==1 && result.empty());
    };
    boundary([](Item& i){i.motionKey=1;});
    boundary([](Item& i){i.mesh.world[12]=1;});
    boundary([](Item& i){i.mesh.uvOffset=12;});
    boundary([](Item& i){i.mesh.stride=20;});
    boundary([](Item& i){i.vertex=std::make_shared<Resource>(*i.vertex);});
    boundary([](Item& i){i.resolvedFirst++;});
    boundary([](Item& i){i.mesh.start++;});
    boundary([](Item& i){i.index.reset();});
    vb->dynamic=true;
    assert(build(items,0,result)==1);
    vb->dynamic=false;
    for (auto& i:items) { i.mesh.strip=false; i.mesh.triangles=1; }
    assert(build(items,1,result)==3);
    assert((result==std::vector<uint16_t>{40,41,42,50,51,52,60,61,62}));
    items.back().mesh.strip=true;
    assert(build(items,1,result)==2);

    StaticIndexCache<unsigned> cache;
    auto find=[&](size_t first) {
        return cache.find(&items[first],staticRun(items,first));
    };
    assert(!find(0));
    auto slot=find(0);
    assert(slot && !*slot);
    *slot=42;
    assert(*find(0)==42);
    auto owner=std::const_pointer_cast<Resource>(items[1].index);
    ++owner->revision;
    assert(!find(0));
    assert(!*find(0));
    owner.reset();
    std::swap(items[0],items[1]);
    assert(!find(0));
    items[1].mesh.start=0;
    assert(!find(0));
    items[1].index=std::make_shared<Resource>(*items[1].index);
    assert(!find(0));
    cache.prune();
    assert(find(0));
    for (auto& i:items) i.mesh.strip=true;
    assert(!find(0));
    StaticIndexCache<unsigned> tiny(1);
    auto run=staticRun(items,0);
    for (int i=0;i<3;++i) assert(!tiny.find(items.data(),run));

    // Keep the first run hot while filling every slot. Only the second
    // oldest key should be evicted when the 513th run arrives.
    StaticIndexCache<unsigned> lru;
    auto wide=std::make_shared<Resource>();
    wide->bytes.resize(2048);
    items[0].index=wide;
    auto lookup=[&](unsigned start) {
        items[0].mesh.start=start;
        return lru.find(items.data(),run);
    };
    for (unsigned i=0;i<512;++i) assert(!lookup(i));
    *lookup(0)=17;
    assert(!lookup(512));
    assert(*lookup(0)==17 && !lookup(1));
    wide.reset();

    // Expired snapshots release the cache reference, while a previously
    // submitted draw can continue to hold the buffer.
    StaticIndexCache<std::shared_ptr<int>> pooled;
    assert(!pooled.find(items.data(),run));
    auto retained=std::make_shared<int>(17);
    *pooled.find(items.data(),run)=retained;
    assert(retained.use_count()==2);
    items.clear();
    pooled.prune();
    assert(retained.use_count()==1 && *retained==17);
}
