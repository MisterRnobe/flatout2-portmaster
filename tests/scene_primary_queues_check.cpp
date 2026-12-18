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
    // No observed records are needed for assembly.
    assert(audit.assemble(mirror,600,1,trees,vehicles));
    auto& draws=audit.plan.buckets[1];
    // Host-only publication must reject any leftover guest input.
    PrimaryQueueAudit host;
    host.owned=true;
    host.plan=audit.plan;
    assert(!host.publish(mirror));
    mirror.inventorySlots[1].end=1000;
    assert(host.publish(mirror) && host.produced==5);
    assert(mirror.inventorySlots[1].end==1000 && host.limit(1,1000)==1080);
    assert(host.limit(2,0)==0 && !host.take(1,1000,1000));
    auto records=host.take(1,1000,1080);
    assert(records && records->at(0)==(NodeMirror::Record{400,0,7,0}));
    assert(host.limit(1,1000)==1080);
    host.records[1].clear();
    assert(host.limit(1,1000)==1000);
    assert(draws.size()==5 && draws.front().key==7 && draws.back().key==7);
    assert(audit.publish(mirror) && audit.records[1][1]==(NodeMirror::Record{400,300,0,42}));
    assert(!audit.take(1,2000,2080));
    assert(audit.take(1,1000,1080)==&audit.records[1]);
    assert(!audit.take(1,1000,1080) && audit.declined==2);
    audit.records[13]={{10,20,30,40},{50,60,70,80}};
    audit.ranges[13]={2000,2032,2032,0};
    auto input=audit.bindTree(13,2000,2032);
    assert(input && !audit.bindTree(13,2000,2032));
    assert(input->records==&audit.records[13] && input->slot==13);
    input->submitted=2;
    audit.finishTree();
    assert(!audit.invalid && audit.treeReads[3]==2 && audit.records[13].empty());
    mirror.inventorySlots[1].limit=1064;
    assert(audit.assemble(mirror,600,1,trees,vehicles) && draws.size()==4 && audit.plan.dropped==1);
    mirror.traversal.clear();
    assert(!audit.assemble(mirror,600,1,trees,vehicles));
    audit.records[16]={{1,0,3,4}};
    audit.ranges[16]={2000,2016,2016,0};
    audit.bindTree(16,2000,2016)->submitted=1;
    audit.finishTree();
    assert(!audit.invalid && audit.treeReads[6]==1);
    audit.records[16]={{1,0,3,4}};
    audit.ranges[16]={2000,2016,2016,0};
    assert(audit.bindTree(16,2000,2016));
    audit.finishTree();
    assert(audit.invalid==1 && audit.treeReads[6]==1);
    audit.records[14].resize(65);
    audit.ranges[14]={2000,3040,3040,0};
    audit.bindTree(14,2000,3040)->submitted=64;
    audit.finishTree();
    assert(audit.invalid==2 && !audit.treeReads[4]);
}
