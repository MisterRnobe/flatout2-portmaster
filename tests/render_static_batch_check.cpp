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
    assert(staticRun(items,0,result)==4);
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
        assert(staticRun(copy,0,result)==2);
        assert(staticRun(copy,1,result)==1 && result.empty());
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
    assert(staticRun(items,0,result)==1);
    vb->dynamic=false;
    for (auto& i:items) { i.mesh.strip=false; i.mesh.triangles=1; }
    assert(staticRun(items,1,result)==3);
    assert((result==std::vector<uint16_t>{40,41,42,50,51,52,60,61,62}));
    items.back().mesh.strip=true;
    assert(staticRun(items,1,result)==2);
}
