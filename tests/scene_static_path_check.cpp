// One opaque surface and one two-UV terrain surface sharing a resident VB/IB.
// Exercise the cache boundary, submission ownership and a later buffer update.
#include "scene_bucket_fixture.h"
#include "../runtime/guest/scene_track.h"
#include "../runtime/render/commands.h"
#include "../runtime/scene/prepared_geometry.h"
#include <cassert>
#include <cstring>

int main() {
    using namespace fo2scene;
    constexpr uint32_t view=32, env=512, owner=8192, base=10000, terrain=base+52;
    constexpr uint32_t fixed=10400, mat=11000, detailMat=11200, vb=12000, ib=12100;
    std::vector<uint32_t> data(4096);
    auto at=[&](uint32_t a) { return data.data()+a/4; };
    *at(view+0x1a4)=env+48;
    *at(env+0x1804)=owner;
    auto h=at(owner+0x110);
    h[0]=env; h[1]=0x20001; h[3]=base; h[4]=fixed;
    h[23]=h[24]=*at(base-4)=*at(fixed-4)=2;
    for (unsigned i=0;i<2;++i) {
        auto record=at(fixed+36*i);
        record[0]=0x67d558; record[2]=base+52*i;
        auto m=at(record[2]);
        m[0]=i ? detailMat : mat;
        m[3]=0x202; m[4]=28; m[5]=4; m[6]=0x10003; m[7]=3;
        m[9]=vb; m[10]=ib;
    }
    at(vb)[7]=28; at(vb)[9]=20; at(ib)[7]=30;
    at(detailMat)[36]=3;
    at(mat)[0]=at(detailMat)[0]=13000; at(13000)[20]=777;
    at(detailMat)[1]=13200; at(13200)[20]=778;
    float vertices[3][7]={{0,0,3},{0,1,3},{1,0,3}};
    uint16_t indices[]={0,1,2};
    auto upload=[&] {
        resources.upload(20,false,sizeof vertices,0,vertices,sizeof vertices,false,false);
    };
    upload();
    resources.upload(30,true,sizeof indices,0,indices,sizeof indices,false,false);
    for (auto id:{777,778}) resources.publishImage(id,std::make_shared<fo2render::Image>(),false);
    unsigned meshReads=0, wrapperReads=0;
    auto read=[&](uint32_t a,void* out,size_t n) {
        if (uint64_t(a)+n>data.size()*4) return false;
        meshReads+=a==base || a==terrain;
        wrapperReads+=a==vb || a==ib+28;
        std::memcpy(out,reinterpret_cast<uint8_t*>(data.data())+a,n);
        return true;
    };
    fo2guest::Track track;
    track.prepare(read,view);
    assert(track.lookup.count(base) && !track.lookup.count(terrain));
    const auto& cached=track.meshes.at(track.lookup.at(base)).item;
    assert(cached.bounded && cached.validForDraw());
    meshReads=wrapperReads=0;
    track.prepare(read,view);
    assert(!meshReads && !wrapperReads);
    Packet packet;
    packet.material.baseColor=fo2guest::baseColor(read,detailMat);
    packet.material.detail=fo2guest::terrainDetail(read,detailMat);
    assert(packet.material.detail==778);
    Mesh mesh;
    assert(fo2guest::readMesh(read,{terrain,0,0,identity},0,mesh,0));
    assert(meshReads==1 && wrapperReads==2 && fo2guest::terrainLayout(mesh));
    assert(mesh.updatedVertices.empty() && mesh.updatedIndices.empty());
    assert(packet.add(std::move(mesh)));
    auto submission=Submission::resolve(std::move(packet),resources);
    assert(submission);
    const auto& item=submission->items.front();
    assert(item.vertex==cached.vertex && item.index==cached.index);
    assert(!item.mesh.vb && !item.mesh.ib && item.validForDraw());
    PreparedGeometry prepared;
    Visibility visibility;
    prepared.prepare(*submission,visibility,true);
    assert(prepared.textured && prepared.hidden.size()==1 && !prepared.hidden[0]);
    vertices[0][0]=.5f;
    upload();
    assert(!track.current());
    track.prepare(read,view);
    assert(track.current() && track.meshes.at(track.lookup.at(base)).item.vertex!=item.vertex);
    assert(item.validForDraw() && std::memcmp(item.vertices().data(),vertices,sizeof vertices)!=0);
}
