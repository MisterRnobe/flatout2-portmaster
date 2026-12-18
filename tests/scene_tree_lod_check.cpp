#include "../runtime/guest/tree_audit.h"
#include <cassert>

int main() {
    using namespace fo2scene;
    TreeLod input;
    input.bands[0]={400,180,120,4.25f};
    input.bands[1]={256,100,60,6.375f};
    TreeSource tree;
    tree.id=42;
    tree.trunk={1,11};
    tree.leaves={2,12};
    tree.detail={3,13};
    tree.distant={4,14};
    TreePlan plan;
    auto build=[&](float z) {
        tree.world[12]=200;
        tree.world[14]=z;
        input.trees={tree};
        assert(plan.build(input,identity,1));
    };
    build(120);
    assert(plan.nearOnly==1 && plan.buckets[0][0].key==0);
    assert(plan.buckets[1][0].flags==0xffffffff && plan.buckets[3][0].transform==42);
    assert(plan.buckets[5].empty());
    build(150);
    assert(plan.blended==1 && plan.buckets[1][0].flags==0x7fffffffu);
    assert(plan.buckets[3][0].flags==0x7f000000u && plan.buckets[5][0].flags==0x80000000u);
    input.rounding=TreeLod::Rounding::TowardZero;
    build(150);
    assert(plan.buckets[5][0].flags==0x7f000000u);
    build(180);
    assert(plan.farOnly==1 && plan.buckets[0].empty() && plan.buckets[5][0].flags==0xff000000);
    build(400);
    assert(plan.farOnly==1);
    build(401);
    assert(plan.rejected==1 && plan.buckets[5].empty());
    tree.category=1;
    build(80);
    assert(plan.buckets[2].size()==1 && plan.buckets[4].size()==1 && plan.buckets[6].size()==1);
    tree.distant={};
    build(130);
    assert(plan.nearOnly==1 && plan.buckets[6].empty());
    tree.category=2;
    input.trees={tree};
    assert(!plan.build(input,identity,1));

    // Slot 13 carries the tree address. The world matrix starts at +16.
    uint8_t bytes[4096]{};
    float limits[4][2]={{400,256},{180,100},{120,60},{4.25f,6.375f}};
    auto put=[&](uint32_t at,auto v){std::memcpy(bytes+at,&v,sizeof v);};
    auto read=[&](uint32_t at,void* out,size_t n){
        if (at==0x69ba70 && n==sizeof limits) { std::memcpy(out,limits,n); return true; }
        if (uint64_t(at)+n>sizeof bytes) return false;
        std::memcpy(out,bytes+at,n);
        return true;
    };
    constexpr uint32_t context=0x100,camera=0x300,node=0x500,detail=0x700,distant=0x740;
    put(camera+0x11c,2.f);
    put(node,0x67b190u);
    put(node+12,distant);
    put(node+0x64,detail);
    auto pose=identity;
    pose[14]=75;
    put(node+16,pose);
    fo2guest::NodeMirror mirror;
    fo2guest::TreeAudit audit;
    auto& view=mirror.view;
    mirror.reset(0x900,camera);
    mirror.visibleContext=context;
    mirror.visit(node,0x67b190);
    mirror.visit(node,0x67b190);
    assert(read(camera+0x11c,&view.scale,4));
    assert(audit.gather(read,context,0,mirror));
    assert(view.foliage.trees.size()==2 && view.foliage.trees[0].world==pose);
    put(node+16,identity);
    assert(plan.build(view.foliage,view.camera,view.scale) && plan.blended==2);
    mirror.reset(0x900,camera);
    assert(view.foliage.trees.empty() && mirror.treeNodes.empty());
    mirror.visibleContext=context;
    mirror.visit(node,0x67b190);
    put(node+8,2u);
    assert(audit.gather(read,context,0,mirror));
    assert(!plan.build(view.foliage,view.camera,view.scale));
}
