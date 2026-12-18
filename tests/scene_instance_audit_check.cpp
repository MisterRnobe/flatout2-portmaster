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
        mirror.visibleContext=context;
        view.scale=2;
        mirror.visit(node,0x67d550);
        mirror.visit(node,0x67d550);
    };
    prepare();
    TrackInstances plan;
    assert(!audit.gather(read,context+4,mirror));
    assert(audit.gather(read,context,mirror) && plan.build(view));
    assert(view.nodes.size()==2 && view.nodes[1].source==CandidateNode::Source::TrackInstance);
    assert(plan.buckets[1].size()==2 && plan.buckets[6].size()==2);
    assert(plan.buckets[1][0].node==0 && plan.buckets[1][1].node==1);
    prepare();
    put(table+0x2c,1u);
    assert(audit.gather(read,context,mirror) && plan.build(view) && plan.empty==2);
    prepare();
    put(table+0x20,0x900u);
    put(table+0x24,20.f);
    put(table+0x28,3u);
    put(table+0x2c,2u);
    put(0xc08,1u);
    mirror.instanceNodes.resize(1);
    assert(audit.gather(read,context,mirror));
    assert(plan.build(view) && plan.buckets[1].size()==2);
    assert(plan.buckets[1][0].mesh==mirror.handle(0xb00));
    assert(plan.buckets[1][1].mesh==mirror.handle(0xc00));
    view.nodes[0].levels[2].first=UINT32_MAX;
    assert(!plan.build(view));
    prepare();
    put(node+0x14,UINT32_MAX);
    assert(!audit.gather(read,context,mirror) && view.nodes.empty() && view.meshes.empty());
}
