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
    PrimaryQueueAudit audit;
    TreePlan trees;
    VehicleDraws vehicles;
    // No observed records are needed for assembly.
    assert(audit.assemble(mirror,600,1,trees,vehicles));
    auto& draws=audit.plan.buckets[1];
    assert(draws.size()==5 && draws.front().key==7 && draws.back().key==7);
    draws[1].transform=UINT32_MAX;
    assert(!audit.publish(mirror));
    draws[1].transform=transform;
    assert(audit.publish(mirror) && audit.produced==5);
    assert(audit.records[1].draws==&draws);
    assert(audit.records[1][1]==(NodeMirror::Record{400,300,0,42}));
    assert(!audit.take(20) && !audit.take(2));
    assert(audit.take(1)==&audit.records[1]);
    assert(!audit.take(1) && audit.declined==3);
    audit.records[1].clear();
    assert(!draws.empty() && audit.records[1].empty());
    audit.plan.buckets[13].assign(2,draws.front());
    audit.plan.buckets[14].assign(65,draws.front());
    audit.plan.buckets[16].assign(1,draws.front());
    assert(audit.publish(mirror));
    auto input=audit.bindTree(13);
    assert(input && !audit.bindTree(13) && !audit.publish(mirror));
    input->submitted=2;
    audit.finishTree();
    assert(!audit.invalid && audit.treeReads[3]==2 && audit.records[13].empty());
    audit.bindTree(16)->submitted=1;
    audit.finishTree();
    assert(!audit.invalid && audit.treeReads[6]==1);
    audit.bindTree(14)->submitted=64;
    audit.finishTree();
    assert(audit.invalid==1 && !audit.treeReads[4]);
    mirror.traversal.clear();
    assert(!audit.assemble(mirror,600,1,trees,vehicles));
}
