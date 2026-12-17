#include "../runtime/guest/track_audit.h"
#include <cassert>

int main() {
    using namespace fo2scene;
    auto p=identity;
    p[11]=1;
    p[15]=0;
    p[10]=0.9f;
    fo2guest::Track track;
    for (unsigned i=0;i<32;++i) {
        float x=i<16 ? 0 : 100;
        fo2guest::Track::Entry entry{};
        entry.box={{x,0,2},{x+1,1,3}};
        entry.item.mesh.world=identity;
        track.meshes.push_back(entry);
    }
    track.shadowTree.build(track.meshes);
    TrackSelection selected;
    selected.select(track.meshes,track.shadowTree,identity,p);
    assert(selected.skipped==16 && selected.indices.size()==16);
    for (unsigned i=0;i<16;++i) assert(selected.indices[i]==i);
    auto camera=identity;
    camera[12]=100;
    selected.select(track.meshes,track.shadowTree,camera,p);
    assert(selected.indices.size()==16 && selected.indices.front()==16);
    assert(track.select(identity,p).indices.front()==0);
    assert(track.select(camera,p).indices.front()==16);
    auto offAxis=p;
    offAxis[8]=5;
    assert(track.select(camera,offAxis).indices.empty());
    assert(track.select(camera,p).indices.size()==16);
    track.meshes.resize(1);
    selected.select(track.meshes,track.shadowTree,identity,p);
    assert(selected.indices.size()==1 && selected.skipped==0);

    uint8_t bytes[4096]{};
    auto put=[&](uint32_t at,auto v){std::memcpy(bytes+at,&v,sizeof v);};
    auto read=[&](uint32_t at,void* out,size_t n){
        if (uint64_t(at)+n>sizeof bytes) return false;
        std::memcpy(out,bytes+at,n);
        return true;
    };
    track.owner=0x100;
    track.base=0x600;
    track.count=3;
    put(0x220,0x400u);
    put(0x270,2u);
    put(0x3fc,2u);
    for (unsigned i=0;i<2;++i) {
        auto at=0x400+i*36;
        auto object=track.base+52*i;
        put(at,0x67d558u);
        put(at+8,object);
        put(at+12,i ? 100.f : 0.f);
        put(at+20,10.f);
        put(at+32,1.f);
        put(object,0x900u);
        put(object+8,i ? 0x80000006u : 1u);
    }
    auto& tree=track.meshes[0];
    tree.object=track.base+104;
    tree.material=0x990;
    tree.tree=true;
    tree.leaf=2;
    fo2guest::NodeMirror mirror;
    auto& view=mirror.view;
    view.complete=true;
    CandidateDraw draw;
    draw.mesh=mirror.handle(track.base);
    draw.material=mirror.handle(0x900);
    float depth=9.1f;
    std::memcpy(&draw.depthKey,&depth,4);
    view.buckets[1]={draw,draw};
    view.buckets[4]={draw};
    fo2guest::TrackAudit audit;
    audit.compare(read,track,mirror,p);
    assert(audit.views==1 && !audit.invalid && !audit.wrongKeys);
    assert(view.surfaces.size()==3 && view.surfaces[2].slot==12);
    assert(view.surfaces[0].visible && !view.surfaces[1].visible && view.surfaces[2].visible);
    assert(view.buckets[1][1].surface==0 && view.buckets[4][0].surface==UINT32_MAX);
    assert(audit.groups[0].duplicates==1 && audit.groups[0].shared==1 && audit.other[4]==1);
    std::memcpy(&depth,&view.surfaces[1].depthKey,4);
    assert(depth==10.9f);
    mirror.reset();
    view.complete=true;
    put(0x408,track.base+1);
    audit.compare(read,track,mirror,p);
    assert(audit.invalid==1 && view.surfaces.empty());
}
