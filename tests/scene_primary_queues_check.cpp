#include "../runtime/guest/primary_queue_audit.h"
#include <cassert>

int main() {
    using namespace fo2guest;
    using namespace fo2scene;
    NodeMirror mirror;
    auto& view=mirror.view;
    auto regular=mirror.handle(100),instance=mirror.handle(200),transform=mirror.handle(300);
    auto mesh=mirror.handle(400),material=mirror.handle(500);
    CandidateNode node;
    node.id=regular;
    node.transform=transform;
    node.count=1;
    node.levels[0].count=2;
    node.flags=42;
    view.nodes.push_back(node);
    node.id=instance;
    node.source=CandidateNode::Source::TrackInstance;
    view.nodes.push_back(node);
    view.meshes.push_back({mesh,material,1,false});
    view.meshes.push_back({mesh,material,1,true});
    view.surfaces.push_back({mesh,material,1,7});
    mirror.traversal={{600,0x67d558},{200,0x67d550},{100,0x67ae30},{600,0x67d558}};
    mirror.inventorySlots[1]={1000,1080,1080,0};
    PrimaryQueueAudit audit;
    TreePlan trees;
    VehicleDraws vehicles;
    auto& actual=view.buckets[1];
    // No observed records are needed for assembly.
    assert(audit.assemble(mirror,600,1,trees,vehicles));
    auto& draws=audit.plan.buckets[1];
    assert(draws.size()==5 && draws.front().key==7 && draws.back().key==7);
    for (auto& d:draws) {
        CandidateDraw a;
        a.mesh=d.mesh;
        a.material=d.material;
        a.transform=d.transform;
        a.flags=d.flags;
        a.depthKey=d.key;
        actual.push_back(a);
    }
    audit.compare(mirror,600,1,trees,vehicles,true);
    assert(audit.ready && audit.matched==5 && audit.records[1][1]==(NodeMirror::Record{400,300,0,42}));
    assert(!audit.take(1,2000,2080));
    assert(audit.take(1,1000,1080)==&audit.records[1]);
    assert(!audit.take(1,1000,1080) && audit.declined==2);
    std::swap(actual[0],actual[1]);
    audit.compare(mirror,600,1,trees,vehicles,true);
    assert(!audit.ready && audit.invalid==1 && !audit.take(1,1000,1080));
    mirror.inventorySlots[1].limit=1064;
    assert(audit.assemble(mirror,600,1,trees,vehicles) && draws.size()==4 && audit.plan.dropped==1);
    mirror.traversal.clear();
    audit.compare(mirror,600,1,trees,vehicles,true);
    assert(!audit.ready && audit.invalid==2);
}
