#include "../runtime/guest/material_sampling.h"
#include "../runtime/render/material_parity.h"
#include "../runtime/render/object_graph.h"
#include "../runtime/compat/command_queue.h"
#include "../runtime/guest/object_snapshot.h"
#include <cassert>
#include <vector>

using namespace fo2render;
using namespace fo2render::fifo;

static void checkPipelineOverrides() {
    using namespace fo2guest::gfx;
    using F=StateField;
    fo2guest::GroupBuilder builder;
    builder.append(StateUpdate{F::Raster,0,D3DRS_ALPHATESTENABLE,0});
    builder.append(StateUpdate{F::Raster,0,D3DRS_ALPHAFUNC,5});
    builder.append(StateUpdate{F::Raster,0,D3DRS_ALPHAREF,0});
    builder.append(StateUpdate{F::Raster,0,D3DRS_CULLMODE,D3DCULL_NONE});
    builder.append(StateUpdate{F::Sampler,0,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP});
    fo2scene::MaterialBatch batch{};
    batch.program=fo2scene::GroupProgram::Glass;
    batch.triangles=1;
    builder.append(batch);
    const auto& packet=*builder.seal();
    PipelineState state;
    state.alpha.enabled=true;
    state.alpha.reference=1;
    state.raster.cull=CullMode::Back;
    state.samplers[0].address[0]=state.samplers[0].address[1]=AddressMode::MirrorRepeat;
    packet.materials.at(packet.objects.front().material).pipeline.resolve(state);
    assert(!state.alpha.enabled && state.alpha.compare==Compare::Greater && state.alpha.reference==0);
    assert(state.raster.cull==CullMode::None);
    assert(state.samplers[0].address[0]==AddressMode::Repeat);
    assert(state.samplers[0].address[1]==AddressMode::MirrorRepeat);
}

static void checkObjectGraph() {
    ObjectGraph graph;
    ObjectGraph::Stats stats;
    fo2guest::GroupBuilder builder;
    fo2scene::MaterialBatch batch{};
    batch.triangles=1;
    // The second revision cannot be installed until both draws consume the first.
    for (unsigned i=0;i<37;++i) {
        if (i==0 || i==2) builder.append(GroupUpload{nullptr,nullptr,i,4,true});
        batch.start=i;
        builder.append(batch);
    }
    // A final state-only snapshot must apply all remaining uploads.
    for (unsigned i:{37,38}) builder.append(GroupUpload{nullptr,nullptr,i,4,true});
    const auto& group=*builder.seal();
    for (unsigned replay=0;replay<2;++replay) {
        unsigned prepared=0,issued=0,version=0,committed=0;
        graph.run(group,[&](auto& upload) {
            assert(prepared==issued && issued==std::min(upload.offset,37u));
            ++version;
        },[&](unsigned slot,auto& item) {
            assert(version==(prepared<2 ? 1u : 2u));
            assert(item.range.start==prepared && slot==prepared-issued);
            ++prepared;
        },[&](unsigned slot,auto& item) {
            assert(issued==item.range.start && !committed);
            assert(prepared==(issued<2 ? 2 : issued<18 ? 18 : issued<34 ? 34 : 37));
            assert(slot==(issued<2 ? issued : (issued-2)%16));
            ++issued;
        },[&](auto& last) {
            assert(!last.range.triangles && issued==37 && version==4);
            ++committed;
        },&stats);
        assert(committed==1);
    }
    assert(stats.groups==2 && stats.prepared==74 && stats.issued==74 && stats.published==2);
    assert(stats.uploads==8 && stats.applied==8 && stats.batched==74 && stats.segments==10);
    fo2guest::GroupBuilder single(false);
    single.append(batch);
    graph.run(*single.seal(),[](auto&){assert(false);},[](unsigned slot,auto&){assert(!slot);},
              [](unsigned slot,auto&){assert(!slot);},[](auto&){assert(false);},&stats);
    assert(stats.singles==1 && stats.issued==75 && stats.published==2);
    // A throwing final draw must leave compatibility queries untouched.
    fo2guest::GroupBuilder ordinary;
    for (unsigned i=0;i<19;++i) ordinary.append(batch);
    const auto& draws=*ordinary.seal();
    unsigned finished=0;
    try {
        graph.run(draws,[](auto&){assert(false);},[](unsigned,auto&){},
                  [&](unsigned,auto&){if (++finished==19) throw std::runtime_error("draw");},
                  [](auto&){assert(false);});
        assert(false);
    } catch (const std::runtime_error&) { assert(finished==19); }
    unsigned issued=0;
    try {
        graph.run(group,[](auto& u){if (u.offset==2) throw std::runtime_error("upload");},
                  [](unsigned,auto&){},[&](unsigned,auto&){++issued;},[](auto&){assert(false);});
        assert(false);
    } catch (const std::runtime_error&) { assert(issued==2); }
}

static void checkGroupPackets() {
    fo2guest::GroupBuilder builder;
    assert(!builder.seal());
    using F=StateField;
    using namespace fo2guest::gfx;
    fo2guest::MaterialScope scope;
    auto* owner=reinterpret_cast<MaterialBindings*>(&builder); // identity only
    scope.begin(owner,2);
    scope.write({F::Sampler,0,D3DSAMP_MINFILTER,D3DTEXF_POINT});
    StateUpdate keys[]={{F::Raster,0,D3DRS_ZWRITEENABLE,1},
                        {F::Raster,0,D3DRS_ZWRITEENABLE,0},
                        {F::Sampler,1,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP},
                        {F::Texture,14,0,0,nullptr}};
    builder.append(MaterialRun{keys,4});
    unsigned char vertices[]={1,2,3};
    builder.append(GroupUpload{nullptr,vertices,4,3,true});
    const float matrix[16]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    const float row[4]={30,31,32,33};
    builder.append(StateUpdate{F::VertexFloat,0,0,4,nullptr,matrix});
    fo2scene::MaterialBatch batch{};
    batch.program=fo2scene::GroupProgram::Glass;
    batch.triangles=1;
    for (unsigned index:{2,1,0,0,1,2}) {
        if (index==1) builder.append(StateUpdate{F::VertexFloat,1,0,1,nullptr,row});
        batch.start=index;
        builder.append(batch,scope.publish(0));
    }
    scope.end(owner);
    const auto* packet=builder.seal();
    assert(packet && !builder.seal() && packet->objects.size()==6);
    assert(packet->objects.front().sampling && packet->objects.front().sampling==packet->objects.back().sampling);
    assert(!*packet->objects.front().sampling->pipeline.sampling[0].minLinear);
    assert(packet->uploads.size()==1 && packet->uploads[0].data==vertices);
    assert(packet->objects[1].endUpload==1);
    auto& style=packet->materials.at(packet->objects[1].material);
    assert(packet->raster.size()==1 && packet->raster.front().value==0 && packet->samplers.size()==1 && style.textures[14] && !*style.textures[14] && !style.textures[0]);
    PipelineState pipe;
    pipe.raster.depthWrite=true;
    style.pipeline.resolve(pipe);
    assert(!pipe.raster.depthWrite && pipe.samplers[1].address[0]==AddressMode::ClampToEdge);
    std::vector<unsigned> order;
    for (const auto& object:packet->objects) if (object.range.triangles) {
        order.push_back(object.range.start);
        assert(object.range.program==batch.program);
        assert(object.material==packet->objects[1].material);
        MaterialState properties{};
        for (auto k=object.firstSlice;k<object.endSlice;++k) packet->slices[k].apply(properties);
        assert(properties.clip()[0]==1 && properties.clip()[15]==16);
        assert(properties.clip()[4]==(order.size()==1 ? 5 : 30));
        assert(object.firstGap==object.endGap);
    }
    assert((order==std::vector<unsigned>{2,1,0,0,1,2}));
    for (unsigned i=0;i<10000;++i) {
        builder.append(StateUpdate{F::Raster,0,D3DRS_ALPHAREF,i});
        if (i%37==0 || i==9999) {
            auto* p=builder.seal();
            assert(p->objects.size()==1 && !p->objects[0].range.triangles);
            assert(p->raster.size()==1 && p->raster[0].value==i);
        }
    }
    assert(packet->objects.size()==6 && packet->uploads[0].data==vertices);
    builder.reset();
    builder.append(batch);
    assert(builder.seal()==packet && packet->objects.size()==1 && packet->gaps.empty());
    assert(packet->raster.empty() && packet->samplers.empty());
    builder.append(StateUpdate{F::VertexFloat,6,0,4,nullptr,matrix});
    builder.append(batch);
    const auto* mixed=builder.seal();
    assert(mixed->gaps.size()==2 && mixed->gaps[0].rows==matrix+4 && mixed->gaps[1].rows==matrix+12);
    GraphicsState state;
    for (const auto& slice:mixed->slices) slice.apply(state.properties);
    for (const auto& gap:mixed->gaps) state.unmapped.store(gap.vertex,gap.offset,gap.rows,gap.count);
    float recovered[16]{};
    assert(state.readFloats(true,6,recovered,4) && !std::memcmp(matrix,recovered,sizeof matrix));
}

static void checkMaterialScope() {
    using namespace fo2guest::gfx;
    using F=StateField;
    struct Resources {
        ResourceBindings::Texture texture(BackendTexture* t) const {
            assert(!t);
            return {};
        }
    };
    fo2guest::MaterialScope scope;
    auto* id=reinterpret_cast<MaterialBindings*>(&scope);
    scope.begin(id,2);
    assert(!scope.accepts({F::Texture,2}) && !scope.accepts({F::Raster,0,14}));
    assert(scope.accepts({F::Texture,1}) && scope.accepts({F::Sampler,0,D3DSAMP_ADDRESSU}));
    scope.write({F::Texture,1});
    scope.write({F::Sampler,0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP});
    scope.write({F::Sampler,1,D3DSAMP_SRGBTEXTURE,0});
    assert(scope.texture(1) && !*scope.texture(1) && !scope.texture(0));
    assert(*scope.sampler(0,D3DSAMP_ADDRESSU)==D3DTADDRESS_CLAMP);
    auto* first=scope.publish(0);
    assert(first==scope.publish(0));
    scope.write({F::Sampler,1,D3DSAMP_SRGBTEXTURE,1});
    auto* second=scope.publish(0);
    assert(second!=first);
    DrawState pass;
    pass.sampled[1].image=std::make_shared<Image>();
    pass.pipeline.srgbMask=6;
    auto a=pass,b=pass;
    second->apply(b,Resources{});
    first->apply(a,Resources{});
    assert(!a.sampled[1].image && pass.sampled[1].image);
    assert(a.pipeline.srgbMask==4 && b.pipeline.srgbMask==6 && pass.pipeline.srgbMask==6);
    assert(a.pipeline.samplers[0].address[0]==AddressMode::ClampToEdge);
    assert(pass.pipeline.samplers[0].address[0]!=AddressMode::ClampToEdge);
    scope.reset(1);
    auto* next=scope.publish(1);
    scope.reset(0);
    scope.end(id);
    assert(!scope.publish(1) && !scope.texture(1) && !scope.sampler(1,D3DSAMP_SRGBTEXTURE));
    assert(*next->pipeline.sampling[1].srgb);
    scope.begin(id,1);
    assert(!scope.sampler(0,D3DSAMP_ADDRESSU));
    scope.end(id);
}

struct TestResources {
    ResourceBindings::Texture texture(BackendTexture* t) const {
        assert(!t);
        return {};
    }
    VertexLayout layout(BackendPipelineResource*) const { return {}; }
    ProgramId program(BackendPipelineResource* p) const { return p ? ProgramId{17,8} : ProgramId{}; }
    ResourceBindings::Stream stream(BackendGeometry* b) const { return {b->data,b->dynamic}; }
    std::pair<std::shared_ptr<Buffer>,unsigned> indices(BackendGeometry* b) const {
        return {b->data,b->indexBytes};
    }
};

static void checkDriverDefaults() {
    using P=fo2scene::GroupProgram;
    fo2guest::GroupBuilder builder;
    fo2scene::MaterialBatch batch{};
    batch.triangles=1;
    batch.program=P::Driver;
    fo2guest::DriverPalette pose;
    // Keep an independent compatibility payload, as on the producer.
    std::array<fo2guest::DriverPalette,18> rows{};
    for (unsigned i=0;i<rows.size();++i) {
        pose.count=5+4*(i ? 1 : fo2guest::DriverPalette::maxBones);
        std::fill_n(pose.rows.begin(),pose.count*4,float(i+1));
        rows[i]=pose;
        builder.append(StateUpdate{StateField::VertexFloat,32,0,pose.count,nullptr,rows[i].rows.data()});
        builder.append(batch,nullptr,&pose);
    }
    const auto& group=*builder.seal();
    pose={};
    assert(group.poses.size()==rows.size());
    MaterialDefaults entry{};
    entry.properties.ambient[0]=23;
    entry.properties.bones.back()=71;
    ObjectGraph graph;
    unsigned issued=0,commits=0;
    std::array<ResolvedObject,ObjectGraph::capacity> inputs;
    graph.run(group,[](const auto&){ assert(false); },
        [&](unsigned slot,const auto& item) {
            inputs[slot]=resolveObject(entry.bindings,entry.properties,group,item,TestResources{});
        },[&](unsigned slot,const auto& item) {
            const auto& object=inputs[slot];
            const auto& m=object.properties;
            auto expected=entry.properties;
            for (auto i=item.firstSlice;i<item.endSlice;++i) group.slices[i].apply(expected);
            assert(!materialDifference(object,entry.bindings,expected));
            const auto params=m.driver();
            assert(params.boneScale[0]==issued+1 && params.clip[2][3]==issued+1);
            assert(params.bones[3][3]==issued+1 && params.ambient[0][0]==23);
            // A shorter upload preserves the untouched register tail and
            // aliases used for readback. Only active matrices are attached.
            assert(params.bones[215][3]==1 && m.bones.back()==71 && m.intensity[0]==1);
            assert(group.poses.at(item.pose-1).bones.size()==(issued ? 16 : 54*16));
            ++issued;
        },[&](const auto&){++commits;});
    assert(issued==18 && commits==1);
    // A filtered update may have no corresponding register slice at all.
    builder.reset();
    builder.append(batch,nullptr,&rows[1]);
    const auto& filtered=*builder.seal();
    assert(filtered.slices.empty() && filtered.poses.size()==1);
    auto frozen=resolveObject(entry.bindings,entry.properties,filtered,filtered.objects.front(),TestResources{});
    rows[1]={};
    assert(frozen.properties.driver().bones[0][0]==2);
    builder.reset();
    batch.program=P::Static2x;
    builder.append(batch);
    const auto* spritePacket=builder.seal();
    assert(spritePacket->poses.empty() && spritePacket->traversal==fo2scene::MaterialTraversal::Ordinary);
    builder.reset();
    batch.program=fo2scene::GroupProgram::Diffuse;
    builder.append(batch);
    assert(builder.seal()->objects.front().range.program==batch.program);
    fo2guest::SingleObjects singles;
    fo2guest::Shadow shadow{};
    batch.program=P::DriverMask;
    auto* mask=singles.capture(shadow,batch,nullptr,&rows[2]);
    assert(!mask->publishState);
    rows[2]={};
    auto result=resolveObject(entry.bindings,entry.properties,*mask,mask->objects.front(),TestResources{});
    assert(result.properties.driver().bones[0][0]==3);
}

static void checkTwoPassDefaults() {
    using namespace fo2guest::gfx;
    using T=fo2scene::MaterialTraversal;
    using F=StateField;
    fo2guest::GroupBuilder builder;
    fo2scene::MaterialBatch batch{};
    batch.program=fo2scene::GroupProgram::Static2x;
    batch.triangles=1;
    float row[]={8,9,10,11};
    builder.append(StateUpdate{F::Raster,0,D3DRS_ALPHAREF,192});
    builder.append(StateUpdate{F::VertexFloat,1,0,1,nullptr,row});
    for (unsigned i=17;i;--i) {
        batch.start=i-1;
        builder.append(batch);
    }
    // A restore after the last reverse draw is inherited by the forward
    // packet, not by the reverse draws or by a subsequent ordinary packet.
    builder.append(StateUpdate{F::Raster,0,D3DRS_ALPHAREF,13});
    const auto& reverse=*builder.seal(T::Reverse);
    builder.append(StateUpdate{F::Texture,0,0,0,nullptr});
    for (unsigned i=0;i<17;++i) {
        batch.start=i;
        builder.append(batch);
    }
    const auto& forward=*builder.seal(T::Forward);
    assert(reverse.traversal==T::Reverse && forward.traversal==T::Forward);
    MaterialDefaults live{};
    live.properties.projectionMatrix[0]=42;
    live.bindings.sampled[0].image=std::make_shared<Image>();
    ObjectGraph graph;
    unsigned draws=0,commits=0;
    for (const auto* packet:{&reverse,&forward}) {
        const auto defaults=live;
        const bool first=packet->traversal==T::Reverse;
        std::array<ResolvedObject,ObjectGraph::capacity> inputs;
        graph.run(*packet,[](const auto&){ assert(false); },
            [&](unsigned slot,const auto& item) {
                inputs[slot]=resolveObject(defaults.bindings,defaults.properties,*packet,item,TestResources{});
            },[&](unsigned slot,const auto&) {
                const auto& object=inputs[slot];
                assert(object.range.start==(first ? 16-draws : draws-17));
                assert(bool(object.bindings.sampled[0].image)==first);
                assert(object.bindings.pipeline.alpha.reference==(first ? 192 : 13)/255.f);
                assert(object.properties.clip()[0]==42 && object.properties.clip()[4]==8);
                ++draws;
            },[&](const auto& last) {
                assert(bool(last.range.triangles)!=first);
                auto final=resolveObject(defaults.bindings,defaults.properties,*packet,last,TestResources{});
                live={final.bindings,final.properties};
                ++commits;
            });
    }
    assert(draws==34 && commits==2 && !live.bindings.sampled[0].image);
    builder.reset();
    builder.append(batch);
    const auto* spritePacket=builder.seal();
    assert(spritePacket->poses.empty() && spritePacket->traversal==fo2scene::MaterialTraversal::Ordinary);
    builder.reset();
    batch.program=fo2scene::GroupProgram::Diffuse;
    builder.append(batch);
    assert(builder.seal()->objects.front().range.program==batch.program);
}

static void checkIndependentObjects() {
    using Resources=TestResources;
    using namespace fo2guest::gfx;
    using F=StateField;
    DrawState pass;
    pass.viewport.width=640;
    pass.colorTarget=std::make_shared<Image>();
    pass.depthTarget=std::make_shared<Image>();
    pass.sampled[14].image=std::make_shared<Image>();
    pass.sampled[0].image=std::make_shared<Image>();
    pass.pipeline.samplers[0].minLinear=true;
    pass.pipeline.raster.depthWrite=true;
    MaterialState defaults;
    defaults.projectionMatrix[0]=42;
    BackendGeometry vb(256,0,true),ib(24,2,false);
    BackendPipelineResource vs{F::VertexProgram};
    fo2guest::GroupBuilder builder;
    fo2scene::MaterialBatch batch{};
    batch.triangles=1;
    batch.program=fo2scene::GroupProgram::ShadowProjection;
    batch.indexed=true;
    float row[4]={1,2,3,4};
    builder.append(StateUpdate{F::Stream,0,8,24,&vb});
    builder.append(StateUpdate{F::Indices,0,0,0,&ib});
    builder.append(StateUpdate{F::VertexProgram,0,0,0,&vs});
    builder.append(StateUpdate{F::VertexFloat,1,0,1,nullptr,row});
    MaterialSampling local;
    local.textures[0]=nullptr;
    local.pipeline.sampling[0].minLinear=false;
    builder.append(batch,&local);
    batch.start=3;
    builder.append(StateUpdate{F::Texture,14,0,0,nullptr});
    builder.append(StateUpdate{F::Raster,0,D3DRS_ZWRITEENABLE,0});
    builder.append(StateUpdate{F::VertexProgram,0,0,0,nullptr});
    builder.append(batch);
    const auto& g=*builder.seal();
    const MaterialDefaults captured{pass,defaults};
    // Resolve the second draw first, without executing any preceding writes.
    const auto b=resolveObject(pass,defaults,g,g.objects.at(1),Resources{});
    const auto a=resolveObject(pass,defaults,g,g.objects.at(0),Resources{});
    assert(a.bindings.sampled[14].image && !b.bindings.sampled[14].image);
    assert(!a.bindings.sampled[0].image && b.bindings.sampled[0].image==pass.sampled[0].image);
    assert(!a.bindings.pipeline.samplers[0].minLinear && b.bindings.pipeline.samplers[0].minLinear);
    fo2guest::SingleObjects singles;
    fo2guest::Shadow sh{};
    sh.ssValid[0][D3DSAMP_MINFILTER]=true;
    sh.ss[0][D3DSAMP_MINFILTER]=D3DTEXF_LINEAR;
    auto* one=singles.capture(sh,batch,&local);
    auto single=resolveSingle(pass,defaults,*one,Resources{});
    assert(!single.bindings.pipeline.samplers[0].minLinear && !single.bindings.sampled[0].image);
    assert(pass.pipeline.samplers[0].minLinear && pass.sampled[0].image);
    assert(a.bindings.pipeline.raster.depthWrite && !b.bindings.pipeline.raster.depthWrite);
    assert(a.bindings.vertexProgram.hash==17 && !b.bindings.vertexProgram);
    assert(a.range.start==0 && b.range.start==3);
    pass={};
    defaults={};
    // Ambient state has changed, including the inherited row and texture.
    const auto frozen=resolveObject(captured.bindings,captured.properties,g,g.objects[0],Resources{});
    assert(!materialDifference(frozen,a.bindings,a.properties));
    assert(materialDifference(frozen,pass,defaults));
    auto changed=frozen;
    changed.properties.taps[15]=3;
    assert(materialDifference(frozen,changed.bindings,changed.properties));
    changed=frozen;
    changed.bindings.pipeline.samplers[1].lodBias=1;
    assert(materialDifference(frozen,changed.bindings,changed.properties));
    changed=frozen;
    changed.bindings.sampled[14].image.reset();
    assert(materialDifference(frozen,changed.bindings,changed.properties));
    row[0]=99;
    builder.reset();
    builder.append(batch);
    assert(builder.seal()==&g);
    builder.reset();
    for (auto program:{fo2scene::GroupProgram::Static2x,fo2scene::GroupProgram::Water,
                       fo2scene::GroupProgram::Diffuse,fo2scene::GroupProgram::Unknown}) {
        batch.program=program;
        builder.append(batch);
        const ObjectPacket packet{*builder.seal(),captured,nullptr};
        const auto obj=resolveObject(packet.defaults.bindings,packet.defaults.properties,
                                     packet.group,packet.group.objects.front(),Resources{});
        assert(obj.range.program==program && obj.properties.clip()[0]==42);
        assert(obj.bindings.sampled[14].image && !pass.sampled[14].image);
        builder.reset();
    }
    batch.program=fo2scene::GroupProgram::Modulate;
    unsigned char versions[]={9,17};
    for (unsigned i=0;i<19;++i) {
        if (i==0 || i==17) builder.append(GroupUpload{&vb,&versions[i!=0],0,1,true});
        batch.start=i;
        builder.append(batch);
    }
    const auto& projected=*builder.seal();
    auto entry=captured;
    entry.bindings.vertices[0]={vb.data,true};
    unsigned draws=0,commits=0;
    ObjectGraph graph;
    std::array<ResolvedObject,ObjectGraph::capacity> inputs;
    graph.run(projected,[](const auto& upload){ upload.apply(); },
        [&](unsigned slot,const auto& item) {
            inputs[slot]=resolveObject(entry.bindings,entry.properties,projected,item,Resources{});
        },[&](unsigned slot,const auto&) {
            const auto& object=inputs[slot];
            assert(object.range.start==draws && object.properties.clip()[0]==42);
            assert(object.bindings.vertices[0].data->bytes[0]==versions[draws>=17]);
            ++draws;
        },[&](const auto&){ ++commits; });
    assert(draws==19 && commits==1 && vb.discards==2);
    for (auto* object:{&a,&b}) {
        const auto& d=object->bindings;
        assert(d.viewport.width==640 && d.colorTarget && d.depthTarget);
        assert(d.offsets[0]==8 && d.strides[0]==24 && d.vertices[0].data==vb.data);
        assert(d.vertices[0].dynamic && d.indexBuffer==ib.data && d.indexBytes==2);
        assert(object->properties.clip()[0]==42 && object->properties.clip()[4]==1);
    }
}

static void checkSingleSnapshots() {
    using namespace fo2guest::gfx;
    fo2guest::Shadow sh{};
    fo2guest::SingleObjects pages;
    auto& stream=sh.buffers.streams[0];
    stream={std::make_shared<BackendGeometry>(512,0,true),16,24,true};
    std::weak_ptr<BackendGeometry> vertex=stream.storage;
    sh.buffers.indices=std::make_shared<BackendGeometry>(6,2,false);
    sh.buffers.indexValid=true;
    sh.textures[0].known=true; // Explicit unbind, unlike slot 1.
    sh.rsValid[D3DRS_ZWRITEENABLE]=true;
    sh.ssValid[0][D3DSAMP_ADDRESSU]=true;
    sh.ss[0][D3DSAMP_ADDRESSU]=D3DTADDRESS_CLAMP;
    sh.vscValid[0]=sh.vscValid[2]=sh.pscValid[0]=true;
    sh.vsc[0][0]=42;
    sh.vsc[2][1]=7;
    sh.psc[0][2]=3;
    fo2scene::MaterialBatch batch{};
    batch.indexed=batch.triangles=1;
    const auto* first=pages.capture(sh,batch);
    assert(!first->publishState && first->objects.size()==1);
    sh={};
    assert(!vertex.expired());
    for (unsigned i=0;i<512;++i) {
        const auto* next=pages.capture(sh,batch);
        assert(!next->objects[0].geometry.vertices && !next->objects[0].geometry.indices);
        assert(next->gaps.empty() && next->slices.empty());
    }
    assert(first->raster.empty() && first->samplers.empty());
    const auto& item=first->objects.front();
    assert(item.geometry.vertices->buffer==vertex.lock().get() && item.geometry.vertices->offset==16);
    assert(item.geometry.indices && (*item.geometry.indices)->indexBytes==2);
    const auto& m=first->materials.at(item.material);
    assert(m.textures[0] && !*m.textures[0] && !m.textures[1]);
    assert(m.pipeline.depthWrite && !*m.pipeline.depthWrite);
    assert(m.pipeline.sampling[0].address[0]==AddressMode::ClampToEdge);
    MaterialState values{};
    values.projectionMatrix[4]=13;
    for (auto& slice:first->slices) slice.apply(values);
    assert(values.clip()[0]==42 && values.clip()[4]==13 && values.clip()[9]==7);
    assert(values.visibility[2]==3);
    // Inherit once at FIFO entry. Changing the live adapter or retiring
    // producer storage must not affect the native draw, even for sparse rows.
    DrawState live{};
    live.sampled[0].image=live.sampled[1].image=std::make_shared<Image>();
    live.vertexProgram={17,8};
    live.viewport.width=800;
    MaterialState inherited{};
    inherited.projectionMatrix[4]=13;
    const auto frozen=resolveSingle(live,inherited,*first,TestResources{});
    const auto reference=resolveObject(live,inherited,*first,item,TestResources{});
    assert(!materialDifference(frozen,reference.bindings,reference.properties));
    assert(live.sampled[0].image && !frozen.bindings.sampled[0].image);
    assert(frozen.bindings.sampled[1].image==live.sampled[1].image);
    live={};
    inherited={};
    assert(materialDifference(frozen,live,inherited));
    auto invalid=[&](GroupPacket packet) {
        try {
            resolveSingle(live,inherited,packet,TestResources{});
            assert(false);
        } catch (const std::logic_error&) {}
    };
    auto bad=*first;
    bad.publishState=true;
    invalid(bad);
    bad=*first;
    bad.uploads.push_back({});
    invalid(bad);
    bad=*first;
    bad.objects.push_back(item);
    invalid(bad);
    bad.objects.clear();
    invalid(bad);
    pages.reset();
    assert(vertex.expired());
    const auto* reused=pages.capture(sh,batch);
    assert(reused==first && !reused->publishState && reused->slices.empty());
    assert(frozen.bindings.vertices[0].data && frozen.bindings.indexBuffer);
    assert(frozen.bindings.vertexProgram.hash==17 && frozen.bindings.viewport.width==800);
    assert(frozen.properties.clip()[0]==42 && frozen.properties.clip()[4]==13);
    assert(frozen.properties.clip()[9]==7 && frozen.properties.visibility[2]==3);
}

int main() {
    checkSingleSnapshots();
    checkDriverDefaults();
    checkTwoPassDefaults();
    checkIndependentObjects();
    checkPipelineOverrides();
    checkObjectGraph();
    checkGroupPackets();
    checkMaterialScope();
    CommandContext device,other;
    Cmd cmd{};
    cmd.context=&device;
    for (unsigned op=0;op<OpCount;++op) {
        cmd.op=op;
        bool legal=op==OpDraw || op==OpScene || op==OpStateUpdate;
        assert(canPrefix(cmd,&device,0,0)==legal);
        assert(canPrefix(cmd,&device,1,1)==legal);
        assert(!canPrefix(cmd,&other,0,0));
        assert(!canPrefix(cmd,&device,1,0));
        assert(!canPrefix(cmd,nullptr,0,0));
    }
    cmd.op=OpDraw;
    cmd.materialCount=1;
    assert(!canPrefix(cmd,&device,0,0));

    MaterialPages frames[2];
    MaterialPass scratch{};
    assert(!frames[0].store(scratch).count);
    assert(!scratch.append({StateField::Stream}));
    assert(!scratch.append({StateField::Raster,0,256}));
    assert(!scratch.append({StateField::VertexFloat,0,0,1}));
    assert(!scratch.append({StateField::Texture,16}));
    std::vector<Cmd> queue;
    const unsigned vertices=10,indices=20;
    DrawPacket draw{};
    draw.start=42;
    draw.elements=17;
    // Force page boundaries and owner vector growth. Preserve the inline
    // vertex/index payload and all previous fields while scratch is reused.
    for (unsigned packet=0;packet<4096;++packet) {
        scratch.count=0;
        unsigned n=packet%16+1;
        for (unsigned j=0;j<n;++j)
            assert(scratch.append({StateField::Raster,0,j,packet*16+j}));
        if (n==16) assert(!scratch.append({StateField::Raster}));
        auto run=frames[0].store(scratch);
        cmd.material=run.fields;
        cmd.materialCount=uint8_t(run.count);
        cmd.p0=&vertices;
        cmd.p1=&indices;
        cmd.store(draw);
        queue.push_back(cmd);
    }
    auto retained=frames[1].store(scratch);
    for (unsigned packet=0;packet<queue.size();++packet) {
        auto& next=queue[packet];
        assert(next.materialCount==packet%16+1);
        assert(next.p0==&vertices && next.p1==&indices);
        auto data=next.load<DrawPacket>();
        assert(data.start==42 && data.elements==17);
        for (unsigned j=0;j<next.materialCount;++j)
            assert(next.material[j].value==packet*16+j);
    }
    frames[0].reset();
    scratch.fields[0].value=73;
    assert(frames[0].store(scratch).fields==queue.front().material);
    assert(retained.fields[0].value==4095*16);
    SyncSlot sync;
    Cmd callback{};
    callback.op=OpFunction;
    callback.sync=&sync;
    cmd=callback;
    assert(!cmd.materialCount && cmd.sync==&sync);
}
