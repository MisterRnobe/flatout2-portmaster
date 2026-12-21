#include "../runtime/scene/billboard.h"
#include <cassert>
#include <cstring>

int main() {
    using namespace fo2scene;
    auto right=billboardRight(3,-4);
    assert(right.x==-0.8f && right.z==-0.6f);
    right=billboardRight(0.0001f,0);
    assert(right.x==1 && right.z==0);
    auto passes=billboardPasses(7,48,0x102);
    assert(passes[0].blend==0 && passes[0].threshold==192);
    assert(passes[0].flags==0x140 && passes[0].depth==4);
    assert(passes[1].blend==7 && passes[1].threshold==48);
    assert(passes[1].flags==0x142 && passes[1].depth==2);
    Billboard tree{10,7,5,4,2,0x100c0402,0xf0123456};
    auto q=billboardQuad(tree,0.5f,-0.75f,0x80000000);
    constexpr uint32_t c=0x80123456;
    BillboardQuad expected{{{8,9,8,c,.125f,.25f},{12,9,2,c,.75f,.25f},
                            {12,5,2,c,.75f,1},{8,5,8,c,.125f,1}}};
    assert(!std::memcmp(&q,&expected,sizeof q));
    // Rotated and translated local cluster, independent instance tint and fade.
    FoliageTransform pose{{0,0,1,0, 0,1,0,0, -1,0,0,0, 15,0,-5,1},2,0.5f};
    tree.halfWidth=2;
    tree.halfHeight=4;
    tree.color=0xffffffff;
    auto foliage=foliageQuad(tree,pose,{0.5f,-0.75f},0x42123456,0x80000000);
    assert(!std::memcmp(&foliage,&expected,sizeof foliage));
    BillboardBatch batch;
    batch.entries={{1,1,tree},{2,2,tree},{1,3,tree},{4,4,tree}};
    batch.sort();
    assert(batch.entries[0].alpha==4 && batch.entries[1].alpha==2);
    assert(batch.entries[2].alpha==1 && batch.entries[3].alpha==3);
}
