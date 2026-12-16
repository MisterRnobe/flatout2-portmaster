#include "../runtime/scene/shadow_gather.h"
#include <cassert>
#include <random>

using namespace fo2scene;

static void treeCheck() {
    struct Entry { Bounds box; Item item; };
    std::vector<Entry> track(1025);
    std::mt19937 rng(139);
    std::uniform_real_distribution<float> uniform(-1,1);
    for (auto& entry:track) {
        entry.item.mesh.world=identity;
        for (unsigned j=0;j<3;++j) {
            float center=uniform(rng)*(j==1 ? 10 : 600);
            float extent=10*(1+uniform(rng));
            entry.box.lo[j]=center-extent;
            entry.box.hi[j]=center+extent;
        }
    }
    // A very large surface straddles both cascades and many node boundaries.
    track[0].box={{-700,-5,-700},{700,5,700}};
    ShadowTree tree;
    tree.build(track);
    GatherStats stats;
    auto compare=[&](Matrix camera,Lighting light) {
        std::array<Matrix,2> projections{sunProjection(camera,light),sunProjection(camera,light,farShadowSpan)};
        std::vector<std::pair<size_t,unsigned>> expected,actual;
        for (size_t i=0;i<track.size();++i) {
            auto mask=cascadeMask(track[i].box,track[i].item.mesh.world,projections);
            if (mask) expected.emplace_back(i,mask);
        }
        tree.visit(track,projections,true,stats,[&](const Entry& e,unsigned mask) {
            actual.emplace_back(&e-track.data(),mask);
        });
        assert(expected==actual);
    };
    // Include a filtered surface and non-contiguous source IDs.
    std::vector<uint16_t> ids(track.size()+1);
    std::iota(ids.begin(),ids.end(),0);
    auto height=ids;
    std::sort(ids.begin()+1,ids.end(),[&](auto a,auto b) {
        return track[a-1].box.lo[0]<track[b-1].box.lo[0];
    });
    std::sort(height.begin()+1,height.end(),[&](auto a,auto b) {
        return track[a-1].box.lo[1]<track[b-1].box.lo[1];
    });
    ids.insert(ids.end(),height.begin(),height.end());
    auto row=[&](const Entry& entry) { return uint32_t(&entry-track.data()+1); };
    float ground=0;
    auto restore=[&](const auto& data) {
        return tree.restore(track,uint32_t(height.size()),data,row,ground,true);
    };
    auto bad=ids;
    bad[1]=bad[2];
    assert(!restore(bad));
    bad=ids;
    std::swap(bad[height.size()+1],bad.back());
    assert(!restore(bad));
    bad=ids;
    bad.back()=65535;
    assert(!restore(bad));
    for (int i=0;i<500;++i) {
        if (i==250) {
            assert(stats.skipped>stats.surfaces/2);
            stats={};
            assert(restore(ids));
            assert(ground==track[height[1+track.size()/4]-1].box.lo[1]);
        }
        Matrix camera=identity;
        camera[12]=uniform(rng)*600;
        camera[14]=uniform(rng)*600;
        Lighting light;
        light.toSun={uniform(rng),1,uniform(rng)};
        auto& n=light.toSun;
        float len=std::sqrt(n[0]*n[0]+1+n[2]*n[2]);
        for (auto& x:n) x/=len;
        compare(camera,light);
    }
    assert(stats.skipped>0);
    // A transformed entry disables the identity-only broad phase.
    track.back().item.mesh.world[12]=12;
    assert(!restore(ids));
    tree.build(track);
    stats={};
    compare(identity,Lighting{{0,1,0}});
    assert(stats.skipped==0);
}

static void revisionCheck() {
    ShadowChecks cache;
    GatherStats stats;
    Lighting light{{0,1,0}};
    std::array<Matrix,2> projections{sunProjection(identity,light),sunProjection(identity,light,farShadowSpan)};
    Resources registry;
    Item item{};
    auto& m=item.mesh;
    m.world=identity; m.vertices=3; m.triangles=1; m.stride=12; m.vb=1;
    float xyz[18]={0,0,0, 0,1,0, 1,0,0, 200,0,0, 201,0,0, 200,1,0};
    uint16_t indices[6]={0,1,2, 0,1,3};
    auto upload=[&] {
        item.vertex=registry.upload(1,false,sizeof xyz,0,xyz,sizeof xyz,false,false);
        item.index=registry.upload(2,true,sizeof indices,0,indices,sizeof indices,false,false);
    };
    auto select=[&] { return cache.select(17,item,projections,stats); };
    upload();
    assert(select()==1 && select()==1);
    assert(stats.reused==3 && stats.indexHits==3);
    m.start=3;
    assert(!select()); // Different index range with an invalid index.
    m.start=0;
    m.minimum=1;
    assert(!select());
    m.minimum=0; m.base=3;
    assert(!select() && stats.early==3);
    m.base=0;
    m.world[12]=200;
    assert(!select() && stats.early==6);
    m.world=identity;
    assert(select()==1);
    // An in-place upload changes the revision without changing ownership.
    item.index.reset();
    indices[2]=9;
    item.index=registry.upload(2,true,sizeof indices,0,indices,sizeof indices,false,false);
    assert(!select());
    indices[2]=2;
    upload();
    assert(select()==1);
    item.vertex.reset();
    for (unsigned i=0;i<3;++i) xyz[3*i]+=200;
    item.vertex=registry.upload(1,false,sizeof xyz,0,xyz,sizeof xyz,false,false);
    assert(!select());
    // A recycled handle with a fresh owner can have the same revision.
    registry.clear();
    upload();
    assert(!select());
    registry.clear();
    for (unsigned i=0;i<3;++i) xyz[3*i]-=200;
    upload();
    assert(select()==1);
    m.base=6;
    assert(!select());
    // Unowned, deformable CPU data must never hit the snapshot cache.
    item.vertex.reset();
    m.base=m.vb=0;
    m.updatedVertices.resize(sizeof xyz);
    std::memcpy(m.updatedVertices.data(),xyz,sizeof xyz);
    assert(select()==1);
    std::memcpy(m.updatedVertices.data(),xyz+9,9*sizeof(float));
    assert(!select());
}
int main() {
    treeCheck();
    revisionCheck();
}
