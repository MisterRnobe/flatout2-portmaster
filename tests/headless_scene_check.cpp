#include "local_resources.h"
#include "../runtime/render/scene_consumer.h"
#include "../runtime/render/material_parity.h"
#include "../runtime/scene/prepared_geometry.h"
#include <cassert>
#include <string>

namespace fo2test {
using Group=MaterialGroup<LocalResources>;
using Packets=ScenePackets<Group,void>;

struct DrawRecord {
    ResolvedObject object;
    // Storage is mutable across uploads, even for an already issued draw.
    Bytes vertices,indices;
    bool operator==(const DrawRecord& other) const {
        auto range=[](const fo2scene::MaterialBatch& b) {
            return std::tie(b.indexed,b.strip,b.start,b.triangles,b.base,b.minimum,b.vertices,b.program);
        };
        return range(object.range)==range(other.object.range) &&
               !materialDifference(object,other.object.bindings,other.object.properties) &&
               vertices==other.vertices && indices==other.indices;
    }
};

struct Trace {
    RasterPass pass;
    TraceScene triangles;
    std::vector<DrawRecord> draws;
    bool operator==(const Trace& b) const {
        return pass.sameInputs(b.pass) && triangles.positions==b.triangles.positions &&
               triangles.meshIds==b.triangles.meshIds && triangles.indices==b.triangles.indices &&
               draws==b.draws;
    }
};

struct Headless {
    SceneConsumer<Packets> consumer;
    SceneConsumer<Packets>::Stats stats;
    Trace trace;
    std::string refusal;

    bool submit(const Packets::Packet& packet) {
        refusal.clear();
        return consumer.submit(packet,LocalResources{},
            [&](const MeshPacket& m,const char* error) {
                if (error) { refusal=error; return false; }
                const auto& scene=*m.submission;
                trace.pass=m.pass;
                for (size_t i=0;i<scene.items.size();++i) {
                    if (m.prepared && m.prepared->hidden.at(i)) continue;
                    const auto& item=scene.items[i];
                    if (!item.validRanges() || !fo2scene::appendTriangles(trace.triangles,item.mesh,
                            scene.camera,item.vertices(),item.indices())) return false;
                }
                return true;
            },
            [&](const auto&,const auto&,const ResolvedObject& object) {
                const auto& b=object.bindings;
                trace.draws.push_back({object,b.vertices[0].data ? b.vertices[0].data->bytes : Bytes{},
                                       b.indexBuffer ? b.indexBuffer->bytes : Bytes{}});
            },&stats);
    }
};
}

int main() {
    using namespace fo2test;
    using namespace fo2render;
    Headless cpu;
    MaterialDefaults live{};
    auto& b=live.bindings;
    b.colorTarget=std::make_shared<Image>();
    b.depthTarget=std::make_shared<Image>();
    b.depthTarget->depth=true;
    b.viewport={0,0,1,1};
    b.sampled[0].image=std::make_shared<Image>();
    b.sampled[1].image=std::make_shared<Image>();
    live.properties.projectionMatrix[0]=42;
    const auto captured=live;
    auto pass=b.rasterPass();
    fo2scene::Submission scene{};
    auto& item=scene.items.emplace_back();
    item.mesh={3,1,12,0,0,0,0,0,7,fo2scene::identity};
    const float xyz[]={0,0,1, 1,0,1, 0,1,1};
    item.mesh.updatedVertices.resize(sizeof xyz);
    std::memcpy(item.mesh.updatedVertices.data(),xyz,sizeof xyz);
    item.mesh.updatedIndices={0,0,1,0,2,0};
    auto hidden=item;
    hidden.mesh.instance=8;
    scene.items.push_back(hidden);
    fo2scene::PreparedGeometry prepared{{0,1},false};
    MeshPacket mesh{&scene,&prepared,pass};

    GeometryStorage vb(sizeof xyz,0,true),ib(6,2,true);
    Group group;
    group.materials.emplace_back().textures[0]=nullptr;
    group.materials.emplace_back().pipeline.depthWrite=false;
    const float changed=9;
    group.uploads={{&vb,xyz,0,sizeof xyz,true},{&ib,scene.items[0].indices().data(),0,6,true},
                   {&vb,&changed,0,sizeof changed,false}};
    const float row[]={4,5,6,7};
    group.slices.push_back({offsetof(MaterialState,projectionMatrix)+sizeof(row),sizeof(row),row});
    // 17 draws cross the scratch limit before a partial stream update.
    for (unsigned i=0;i<19;++i) {
        auto& o=group.objects.emplace_back();
        o.range={1,0,0,1,0,0,3,fo2scene::GroupProgram::Diffuse};
        o.geometry.vertices=GeometryOverrides<GeometryStorage>::Stream{&vb,0,12};
        o.geometry.indices=&ib;
        o.material=i%2;
        o.endSlice=i%2;
        o.endUpload=i<17 ? 2 : 3;
    }
    Group single;
    single.publishState=false;
    single.materials.emplace_back();
    auto& one=single.objects.emplace_back();
    one.range={0,0,0,1,0,0,3,fo2scene::GroupProgram::Color};
    const auto resolved=resolveSingle(b,live.properties,single,LocalResources{});
    const Packets::Single standalone{single,resolved};
    const Packets::Objects batch{group,captured};

    auto replay=[&](unsigned seed) {
        // Prime the same executor with a different previous pass and dirty
        // buffer contents. The tested packets continue to borrow captured inputs.
        b.colorTarget=std::make_shared<Image>();
        b.viewport.width=seed;
        b.sampled[1].image=std::make_shared<Image>();
        b.pipeline.samplers[1].lodBias=float(seed);
        live.properties.projectionMatrix[0]=float(seed);
        assert(cpu.submit(Packets::Objects{group,live}));
        assert(cpu.trace.draws.back().object.properties.clip()[0]==seed);
        assert(vb.upload(0,&seed,sizeof seed,true));
        cpu.trace={};
        cpu.stats={};
        assert(cpu.submit(mesh) && cpu.submit(batch) && cpu.submit(standalone));
        assert(cpu.stats.groups==1 && cpu.stats.singles==1 && cpu.stats.segments==4);
        assert(cpu.stats.applied==3 && cpu.stats.issued==20 && cpu.stats.prepared==20);
        return cpu.trace;
    };
    // Fail during preparation with a live scratch object. The first replay
    // must start with an empty segment and no retained texture owners.
    auto invalid=group;
    invalid.objects[1].pose=1;
    auto refs=b.sampled[1].image.use_count();
    try {
        cpu.submit(Packets::Objects{invalid,captured});
        assert(false);
    } catch (const std::out_of_range&) {}
    assert(b.sampled[1].image.use_count()==refs && cpu.trace.draws.empty());
    const auto first=replay(13);
    const auto second=replay(87);
    assert(first==second && first.pass.sameInputs(pass));
    assert(first.triangles.meshIds==std::vector<uint32_t>{7} && first.triangles.positions.size()==3);
    assert(first.draws.size()==20 && first.draws.back().object.range.program==fo2scene::GroupProgram::Color);
    for (unsigned i=0;i<19;++i) {
        const auto& d=first.draws[i];
        assert(d.object.properties.clip()[0]==42 && d.object.properties.clip()[4]==(i%2 ? 4 : 0));
        assert(bool(d.object.bindings.sampled[0].image)==bool(i%2));
        assert(d.object.bindings.sampled[1].image==captured.bindings.sampled[1].image);
        float x;
        std::memcpy(&x,d.vertices.data(),sizeof x);
        assert(x==(i<17 ? 0 : changed) && d.indices==scene.items[0].indices());
    }
    // A changed explicit input must still change the recorded result.
    cpu.trace={};
    assert(cpu.submit(mesh) && cpu.submit(Packets::Objects{group,live}) && cpu.submit(standalone));
    assert(!(cpu.trace==first));
    single.objects.emplace_back();
    try {
        cpu.submit(standalone);
        assert(false);
    } catch (const std::logic_error&) {}
    scene.images.base=std::make_shared<Image>();
    scene.images.base->parent=pass.color;
    assert(!cpu.submit(mesh) && cpu.refusal=="scene-feedback");
    pass.depth.reset();
    assert(!cpu.submit(mesh) && cpu.refusal=="scene-target");
}
