#include "../runtime/guest/instance_audit.h"
#include <cassert>

int main() {
    using namespace fo2guest;
    using namespace fo2scene;
    uint8_t bytes[4096]{};
    auto put=[&](uint32_t at,auto v){std::memcpy(bytes+at,&v,sizeof v);};
    auto read=[&](uint32_t at,void* out,size_t n){
        if (uint64_t(at)+n>sizeof bytes) return false;
        std::memcpy(out,bytes+at,n);
        return true;
    };
    constexpr uint32_t context=0x100, camera=0x300, node=0x500, table=0x600, world=0x700;
    put(context+0x1ac,0x800u);
    put(context+0x1a8,0x810u);
    put(camera+0x11c,2.f);
    put(0x800,node);
    put(0x808,node);
    put(node,0x67d550u);
    put(node+12,0x55u);
    put(node+0x14,world);
    put(node+0x1c,table);
    auto pose=identity;
    pose[14]=5;
    put(world,pose);
    put(table+0x10,0x900u);
    put(table+0x1c,10.f);
    put(table+0x28,2u);
    put(table+0x2c,UINT32_MAX);
    put(0x930,0xa00u);
    put(0x934,0xa08u);
    put(0xa00,0xb00u);
    put(0xa04,0xc00u);
    put(0xb08,0x10001u);
    put(0xc08,6u);

    NodeMirror mirror;
    InstanceAudit audit;
    auto& view=mirror.view;
    auto prepare=[&] {
        mirror.reset(0xd00,camera);
        view.complete=true;
        for (auto slot:{1,6}) {
            CandidateDraw draw;
            draw.mesh=mirror.handle(slot==1?0xb00:0xc00);
            draw.transform=mirror.handle(world);
            draw.world=pose;
            draw.flags=0x55;
            draw.depthKey=0x40a00000;
            view.buckets[slot]={draw,draw};
        }
    };
    prepare();
    audit.compare(read,context,mirror);
    assert(audit.matched==4 && audit.predicted==4 && !audit.invalid);
    assert(view.nodes.size()==2 && view.nodes[1].source==CandidateNode::Source::TrackInstance);
    assert(view.buckets[1][0].node==0 && view.buckets[1][1].node==1 && view.buckets[6][1].node==1);
    prepare();
    view.buckets[1][0].transform=mirror.handle(world+64);
    ++view.buckets[6][0].depthKey;
    audit.compare(read,context,mirror);
    assert(audit.matched==6 && audit.predicted==8);
    assert(view.buckets[1][0].node==UINT32_MAX && view.buckets[6][0].node==UINT32_MAX);
    prepare();
    put(table+0x2c,1u);
    audit.compare(read,context,mirror);
    assert(audit.empty==2 && audit.predicted==8);
    // Select the third model and compare the generated subsequence with
    // the same two meshes in reversed order in a single bucket.
    prepare();
    put(table+0x20,0x900u);
    put(table+0x24,20.f);
    put(table+0x28,3u);
    put(table+0x2c,2u);
    put(0xc08,1u);
    put(context+0x1a8,0x808u);
    view.buckets[1][0].mesh=mirror.handle(0xc00);
    view.buckets[6].clear();
    audit.compare(read,context,mirror);
    assert(audit.levels[2]==1 && audit.predicted==10 && audit.matched==7);
    assert(view.buckets[1][0].node==UINT32_MAX && view.buckets[1][1].node==0);
    // Rebuild without the guest or the observed records.
    view.buckets[1].clear();
    TrackInstances plan;
    assert(plan.build(view) && plan.buckets[1].size()==2);
    assert(plan.buckets[1][0].mesh==mirror.handle(0xb00));
    assert(plan.buckets[1][1].mesh==mirror.handle(0xc00));
    view.nodes[0].levels[2].first=UINT32_MAX;
    assert(!plan.build(view));
    prepare();
    put(context+0x1a8,0x810u);
    put(0x808,UINT32_MAX);
    audit.compare(read,context,mirror);
    assert(audit.invalid==1 && view.nodes.empty() && view.meshes.empty());
}
