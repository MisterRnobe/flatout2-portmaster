#include "../runtime/render/material_group.h"
#include "../runtime/render/scene_packet.h"
#include <cassert>

using namespace fo2render;

// No platform resource classes or guest state are needed for resolution.
struct LocalResources {
    using Texture=ResourceBindings::Texture;
    using Geometry=GeometryStorage;
    using Pipeline=ProgramId;

    Texture texture(Texture* t) const { return t ? *t : Texture{}; }
    VertexLayout layout(Pipeline*) const { return {}; }
    ProgramId program(Pipeline* p) const { return p ? *p : ProgramId{}; }
    ResourceBindings::Stream stream(Geometry* g) const {
        return g ? ResourceBindings::Stream{g->data,g->dynamic} : ResourceBindings::Stream{};
    }
    std::pair<std::shared_ptr<Buffer>,unsigned> indices(Geometry* g) const {
        return {g ? g->data : nullptr,g ? g->indexBytes : 0};
    }
};

int main() {
    using Group=MaterialGroup<LocalResources>;
    using Packets=ScenePackets<Group,void>;
    MaterialDefaults defaults{};
    defaults.bindings.sampled[0].image=std::make_shared<Image>();
    defaults.bindings.sampled[1].image=std::make_shared<Image>();
    defaults.properties.projectionMatrix[0]=42;
    Group group;
    auto& material=group.materials.emplace_back();
    ProgramId program{37,16};
    material.vertex=&program;
    material.textures[0]=nullptr;
    SamplingOverrides<LocalResources::Texture> local;
    local.textures[2]=std::make_shared<LocalResources::Texture>();
    local.textures[2].value()->image=std::make_shared<Image>();
    local.pipeline.sampling[2].srgb=true;
    GeometryStorage vb(32,0,true),ib(6,2,false);
    const unsigned char byte=19;
    group.uploads.push_back({&vb,&byte,4,1,true});
    auto& item=group.objects.emplace_back();
    item.geometry.vertices.emplace(GeometryOverrides<GeometryStorage>::Stream{&vb,4,12});
    item.geometry.indices=&ib;
    item.range.triangles=1;
    item.range.indexed=true;
    item.sampling=&local;
    item.endUpload=1;
    Packets::Packet packet=Packets::Objects{group,defaults};
    const auto& objects=std::get<Packets::Objects>(packet);
    objects.group.uploads.front().apply();
    auto draw=resolveObject(objects.defaults.bindings,objects.defaults.properties,
                            objects.group,item,LocalResources{});
    assert(draw.bindings.vertices[0].data->bytes[4]==19 && draw.bindings.offsets[0]==4);
    assert(draw.bindings.indexBuffer==ib.data && draw.bindings.indexBytes==2);
    assert(draw.bindings.vertexProgram.hash==37 && draw.properties.clip()[0]==42);
    assert(!draw.bindings.sampled[0].image && defaults.bindings.sampled[0].image);
    assert(draw.bindings.sampled[1].image==defaults.bindings.sampled[1].image);
    assert(draw.bindings.sampled[2].image==local.textures[2].value()->image);
    assert(draw.bindings.pipeline.srgbMask & 4);
    group.publishState=false;
    group.uploads.clear();
    item.endUpload=0;
    auto one=resolveSingle(defaults.bindings,defaults.properties,group,LocalResources{});
    Packets::Packet single=Packets::Single{group,one};
    local.textures[2].reset();
    assert(std::get<Packets::Single>(single).object.bindings.sampled[2].image==draw.bindings.sampled[2].image);
    RasterPass pass{};
    Packets::Packet mesh=MeshPacket{nullptr,nullptr,pass};
    assert(&std::get<MeshPacket>(mesh).pass==&pass);
}
