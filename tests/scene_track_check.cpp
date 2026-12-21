#include "scene_bucket_fixture.h"
#include "../runtime/guest/scene_shadows.h"
#include "../runtime/render/commands.h"
#include <cassert>
#include <cstring>
#include <vector>

int main() {
    using namespace fo2scene;
    auto projection=identity;
    projection[11]=1;
    projection[15]=0;
    projection[10]=.9f;
    Bounds b{{-1,-1,2},{1,1,3}};
    assert(fo2guest::visibleBox(b,identity,projection));
    b.lo[0]=4; b.hi[0]=5;
    assert(!fo2guest::visibleBox(b,identity,projection));
    b.lo[0]=2;
    assert(fo2guest::visibleBox(b,identity,projection));
    b.lo[2]=-3; b.hi[2]=-2;
    assert(!fo2guest::visibleBox(b,identity,projection));

    std::vector<uint32_t> data(8192);
    auto read=[&](uint32_t a,void* out,size_t n) {
        if (uint64_t(a)+n>data.size()*4) return false;
        std::memcpy(out,reinterpret_cast<uint8_t*>(data.data())+a,n);
        return true;
    };
    constexpr unsigned view=32,env=512,owner=8192,object=10000,mat=11000;
    data[(view+0x1a4)/4]=env+48;
    data[(env+0x1804)/4]=owner;
    auto h=data.data()+(owner+0x110)/4;
    h[0]=env; h[1]=0x20001; h[3]=object; h[17]=mat; h[23]=1;
    auto mesh=data.data()+object/4;
    mesh[-1]=1; mesh[0]=mat; mesh[2]=0x80000c06; mesh[3]=0x142;
    mesh[4]=24; mesh[5]=4; mesh[6]=0x10003; mesh[7]=3;
    mesh[9]=12000; mesh[10]=12100;
    data[12000/4+7]=24; data[12000/4+9]=20; data[12100/4+7]=30;
    data[mat/4+35]=20; data[mat/4]=13000; data[13000/4+20]=777;
    float vertices[18]={0,0,3,0,0,0, 0,1,3,0,0,0, 1,0,3,0,0,0};
    uint16_t indices[3]={0,1,2};
    resources.upload(20,false,72,0,vertices,72,false,false);
    resources.upload(30,true,6,0,indices,6,false,false);
    fo2guest::Track track;
    track.prepare(read,view);
    assert(track.meshes.size()==1);
    data[14000/4]=object;
    Packet packet;
    packet.projection=projection;
    assert(track.trees(read,14000,14016,11,mat,packet));
    assert(packet.material.surface.environment==fo2scene::Environment::Leaf);
    assert(packet.material.cutout && packet.material.baseColor==777);
    auto assetsOnly=[&](uint32_t a,void* out,size_t n) {
        assert(a<14000 || a>=14016);
        return read(a,out,n);
    };
    BucketFixture fixture;
    fixture.add({object,0,42,0x80ffffff});
    fixture.add({object,0,43,0xffffffff});
    auto records=fixture.view();
    Packet host;
    host.projection=projection;
    assert(track.trees(assetsOnly,0,0,11,mat,host,&records));
    assert(host.items.size()==2 && host.material.baseColor==packet.material.baseColor);
    fixture.draws[0].transform=1;
    assert(!track.trees(assetsOnly,0,0,11,mat,host,&records));
    auto outside=track;
    outside.meshes.front().box=b;
    outside.selection={};
    Packet hidden;
    hidden.projection=projection;
    assert(outside.trees(read,14000,14016,11,mat,hidden) && hidden.items.empty());
    auto extended=track;
    auto add=[&](float x,float z,unsigned material) {
        auto m=track.meshes.front();
        m.material=material;
        m.box={{x,0,z},{x+1,1,z+1}};
        extended.submitted.push_back(0);
        extended.meshes.push_back(m);
    };
    extended.meshes[0].box={{0,0,200},{1,1,201}};
    add(0,250,mat);
    add(0,305,mat);
    add(0,95,mat);
    add(0,225,mat+4);
    add(0,-230,mat);
    extended.extendTrees(11,mat,packet);
    assert(packet.items.size()==2);
    extended.extendTrees(11,mat,packet);
    assert(packet.items.size()==2);
    assert(!track.trees(read,14000,14016,12,mat,packet));
    Lighting sun;
    sun.valid=true; sun.toSun={0,1,0};
    auto leaf=std::make_shared<fo2render::Image>();
    resources.publishImage(777,leaf,false);
    auto shadow=fo2guest::shadowView(read,15000,identity,sun,0,0,&track);
    resources.retire(777);
    resources.publishImage(777,std::make_shared<fo2render::Image>(),false);
    assert(shadow && shadow->foliage==1 && shadow->cutouts[0]==1 && shadow->leafTextures[0]==leaf);
    assert(!shadow->items.front().mesh.vb && !shadow->items.front().mesh.ib);
    assert(shadow->items.front().valid());
    resources.retire(777);
    assert(track.current());
    resources.retire(20);
    assert(!track.current());
    track.prepare(read,view);
    assert(track.meshes.empty() && packet.items.front().valid());
    mesh[-1]=2;
    track.prepare(read,view);
    assert(track.meshes.empty());
}
