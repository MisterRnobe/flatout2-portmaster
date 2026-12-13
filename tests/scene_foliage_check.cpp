#include "../runtime/scene/foliage.h"
#include <cassert>
using namespace fo2scene;

int main() {
    Item tree{};
    tree.bounded=true;
    auto vb=std::make_shared<Resource>();
    vb->bytes.resize(12*24);
    tree.vertex=vb;
    auto& m=tree.mesh;
    m.world=identity;m.vb=2;m.stride=24;m.uvOffset=16;
    m.vertices=4;m.triangles=2;m.base=1;m.minimum=2;m.start=1;m.strip=true;
    uint16_t src[]={0,2,3,4,5};
    m.updatedIndices.resize(sizeof src);
    std::memcpy(m.updatedIndices.data(),src,sizeof src);
    assert(tree.valid());
    FoliageBatch batch;
    Packet p;
    batch.append(p,tree);
    m.base=6;
    tree.staticBox.hi[0]=10;
    batch.append(p,tree);
    assert(p.items.size()==1 && p.items[0].valid());
    auto& item=p.items[0];
    assert(item.vertex==vb && !item.index && item.staticBox.hi[0]==10);
    uint16_t expected[]={3,4,5,5,4,6,8,9,10,10,9,11};
    assert(item.count()==12 && !std::memcmp(item.indices().data(),expected,sizeof expected));
    tree.vertex=std::make_shared<Resource>(*vb);
    batch.append(p,tree);
    assert(p.items.size()==2 && p.items.back().valid());
    m.world[12]=2;
    batch.append(p,tree);
    assert(p.items.size()==3 && p.items.back().mesh.world[12]==2);
}
