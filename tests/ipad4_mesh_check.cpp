#include "../runtime/guest/scene_reader.h"
#include <cassert>

int main() {
    using namespace fo2scene;
    Resources registry;
    const uint16_t good[]={0,1,2,0,1,4};
    const uint16_t bad[]={0,1,3,0,1,2};
    auto upload=[&](const uint16_t* src,bool dynamic=false) {
        return registry.upload(7,true,sizeof good,0,src,sizeof good,false,dynamic);
    };
    Item item{};
    auto& m=item.mesh;
    m.vertices=3;
    m.triangles=1;
    m.stride=12;
    m.updatedVertices.resize(36);
    item.index=upload(good);
    auto& line=fo2host::pipeline::local();
    assert(item.validForDraw() && item.validForDraw() && line.indexHits==1);
    // Every hit must still validate the current vertex and index extents.
    m.updatedVertices.resize(35);
    assert(!item.validForDraw());
    m.updatedVertices.resize(36);
    m.start=3;
    assert(!item.validForDraw());
    m.start=0;
    m.minimum=1;
    assert(!item.validForDraw());
    m.minimum=0;
    m.vertices=2;
    assert(!item.validForDraw());
    m.vertices=3;
    m.triangles=2;
    assert(!item.validForDraw());
    m.triangles=1;
    // In-place revision, copy-on-write and a recycled handle.
    auto address=item.index.get();
    item.index.reset();
    item.index=upload(bad);
    assert(item.index.get()==address && !item.validForDraw());
    item.index=upload(good);
    assert(item.validForDraw());
    auto pinned=item.index;
    item.index=upload(bad);
    assert(item.index!=pinned && !item.validForDraw());
    registry.retire(7);
    item.index=upload(bad);
    assert(!item.validForDraw());
    item.index=upload(good,true);
    auto hits=line.indexHits;
    assert(item.validForDraw() && item.validForDraw() && line.indexHits==hits);
    item.index.reset();
    m.updatedIndices={0,0,1,0,2,0};
    assert(item.validForDraw());
    m.updatedIndices[4]=3;
    assert(!item.validForDraw());

    unsigned reads=0;
    uint32_t data[128]={};
    auto read=[&](uint32_t a,void* out,size_t n) {
        if (uint64_t(a)+n>sizeof data) return false;
        ++reads;
        std::memcpy(out,reinterpret_cast<uint8_t*>(data)+a,n);
        return true;
    };
    auto h=data+1;
    h[4]=12; h[5]=4; h[6]=3|(1<<16); h[7]=3; h[9]=128; h[10]=192;
    data[32+7]=12; data[32+9]=6; data[48+7]=7;
    fo2guest::GroupHeaders group;
    fo2guest::MeshReuse reuse{nullptr,nullptr};
    reuse.headers=&group;
    Instance instance{4,0,0,identity};
    Mesh a,b;
    assert(fo2guest::readMesh(read,instance,1,a,0,&reuse));
    assert(reads==3);
    instance.world[12]=12;
    assert(fo2guest::readMesh(read,instance,2,b,0,&reuse));
    assert(b.instance==2 && b.world==instance.world && b.ib==a.ib && b.vb==a.vb);
    assert(line.headerHits==3);
    uint8_t vertices[36]={};
    resources.upload(6,false,36,0,vertices,36,false,false);
    resources.upload(7,true,6,0,good,6,false,false);
    Packet packet;
    assert(packet.add(std::move(a)));
    packet.items[0].motionKey=123;
    packet.items[0].rim=true;
    fo2guest::GroupMeshes meshes;
    meshes.remember(instance.object,packet);
    assert(meshes.append(packet,instance,2));
    assert(!packet.items.back().motionKey && !packet.items.back().rim);
    assert(meshes.check(read,instance,2,packet.items.back()));
    auto other=instance;
    other.object+=64; // Same cache slot, different object.
    assert(!meshes.append(packet,other,3));
    fo2guest::GroupMeshes newGroup;
    assert(!newGroup.append(packet,instance,2));
    resources.upload(6,false,36,0,vertices,36,false,true);
    assert(!meshes.check(read,instance,2,packet.items.back()));
    assert(packet.add(std::move(b)));
    newGroup.remember(instance.object,packet);
    assert(!newGroup.append(packet,instance,3));
    fo2guest::GroupHeaders next;
    reuse.headers=&next;
    data[48+7]=0;
    assert(!fo2guest::readMesh(read,instance,3,b,0,&reuse));
}
