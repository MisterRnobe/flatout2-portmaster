#include "../runtime/scene/billboard.h"
#include <cassert>
#include <cstring>

int main() {
    using namespace fo2scene;
    Billboard tree{10,7,5,4,2,0x100c0402,0xf0123456};
    auto q=billboardQuad(tree,0.5f,-0.75f,0x80000000);
    constexpr uint32_t c=0x80123456;
    BillboardQuad expected{{{8,9,8,c,.125f,.25f},{12,9,2,c,.75f,.25f},
                            {12,5,2,c,.75f,1},{8,5,8,c,.125f,1}}};
    assert(!std::memcmp(&q,&expected,sizeof q));
    BillboardBatch batch;
    batch.entries={{1,1,tree},{2,2,tree},{1,3,tree},{4,4,tree}};
    batch.sort();
    assert(batch.entries[0].alpha==4 && batch.entries[1].alpha==2);
    assert(batch.entries[2].alpha==1 && batch.entries[3].alpha==3);
}
