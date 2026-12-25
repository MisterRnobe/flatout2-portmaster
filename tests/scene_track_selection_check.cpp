#include "../runtime/guest/track_audit.h"
#include <cassert>
#if defined(__clang__) || defined(__GNUC__)
#include "../runtime/scene/box4.h"
#include <random>

static void checkPackedBoxes() {
    using namespace fo2scene;
    std::mt19937 rng(528);
    std::uniform_real_distribution<float> sample(-8,8);
    for (unsigned i=0;i<100000;++i) {
        Matrix c=identity,p=identity;
        Bounds box;
        for (unsigned j=0;j<3;++j) {
            box.lo[j]=sample(rng);
            box.hi[j]=box.lo[j]+(i%7 ? std::abs(sample(rng)) : 0);
        }
        if (i%2) for (float& x:c) x=sample(rng);
        if (i%3) for (float& x:p) x=sample(rng);
        else { p[11]=i%2 ? 1 : -1; p[15]=0; }
        assert(visibleBox4(box,c,p)==visibleBoxScalar(box,c,p));
    }
    for (float x:{-1.f,1.f,std::nextafter(1.f,2.f),std::nextafter(-1.f,-2.f)}) {
        Bounds point{{x,x,1},{x,x,1}};
        assert(visibleBox4(point,identity,identity)==visibleBoxScalar(point,identity,identity));
    }
}
#endif

int main() {
#if defined(__clang__) || defined(__GNUC__)
    checkPackedBoxes();
#endif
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
    fo2guest::TrackAudit audit;
    assert(audit.gather(read,track,mirror,p));
    float depth;
    assert(view.surfaces.size()==3 && view.surfaces[2].slot==12);
    assert(view.surfaces[0].visible && !view.surfaces[1].visible && view.surfaces[2].visible);
    std::memcpy(&depth,&view.surfaces[1].depthKey,4);
    assert(depth==10.9f);
    // Queue output uses guest addresses. Local handle numbers may differ.
    auto records=[&](bool sparse) {
        mirror.reset();
        for (auto node:{0x424u,0x400u,0x424u}) mirror.visit(node,0x67d558);
        assert(audit.gather(read,track,mirror,p,sparse));
        auto& q=audit.primary;
        assert(q.assemble(mirror,audit.surfaceBase,audit.surfaceCount,audit.foliage.plan,audit.vehicles.plan));
        assert(q.publish(mirror));
        assert(q.records[1].size()==1 && q.records[6].size()==2);
        return std::vector<fo2guest::SceneRecord>{q.records[1][0],q.records[6][0],q.records[6][1]};
    };
    auto full=records(false);
    assert(full==records(true));
    mirror.reset();
    mirror.visit(0x424,0x67d558);
    auto restricted=[&](uint32_t at,void* out,size_t n) {
        assert(at!=0x400 && at!=track.base);
        return read(at,out,n);
    };
    assert(audit.gather(restricted,track,mirror,p,true));
    assert(!view.surfaces[0].mesh && view.surfaces[1].mesh);
    for (auto bad:{0x3ffu,0x401u,0x448u}) {
        mirror.reset();
        mirror.visit(bad,0x67d558);
        assert(!audit.gather(read,track,mirror,p,true));
    }
    mirror.reset();
    put(0x408,track.base+1);
    assert(!audit.gather(read,track,mirror,p) && view.surfaces.empty());
}
