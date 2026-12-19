#include "../runtime/guest/group_execution.h"
#include "../runtime/guest/group_builder.h"
#include "../runtime/render/object_graph.h"
#include <cassert>

using namespace fo2render;
using namespace fo2guest::gfx;

struct Context : CommandContext {
    GraphicsState live;
    ObjectGraph graph;
    unsigned publications=0,bindings=0,draws=0,singles=0;
    bool reject=false,failLast=false;
};

MaterialDefaults backendMaterialDefaults(CommandContext* raw) {
    auto& state=static_cast<Context*>(raw)->live;
    return {state,state.properties};
}

ResolvedObject backendResolveSingle(CommandContext* raw,const GroupPacket& group) {
    auto& state=static_cast<Context*>(raw)->live;
    return {state,state.properties,group.objects.front().range};
}

fo2guest::GroupState fo2guest::bindGroupResources(CommandContext* raw,const ObjectMaterial&,
                                                  const ObjectGeometry&) {
    auto& c=*static_cast<Context*>(raw);
    ++c.bindings;
    return {c.live,&c.publications};
}

bool fo2DrawScene(CommandContext* raw,const ScenePacket& packet) {
    auto& c=*static_cast<Context*>(raw);
    if (std::holds_alternative<SinglePacket>(packet)) {
        ++c.singles;
        return true;
    }
    const auto& group=std::get<ObjectPacket>(packet).group;
    auto before=c.live.rs[D3DRS_ALPHAREF];
    c.graph.run(group,[](const auto& upload){upload.apply();},[](unsigned,const auto&){},
        [&](unsigned,const auto& item) {
            assert(c.live.rs[D3DRS_ALPHAREF]==before);
            ++c.draws;
            if (c.failLast && item.range.start==18) throw std::runtime_error("last draw");
        });
    return !c.reject;
}

int main() {
    Context c;
    c.live.rs[D3DRS_ALPHAREF]=23;
    MaterialChecks checks;
    fo2guest::GroupBuilder builder;
    using F=StateField;
    fo2scene::MaterialBatch batch{};
    batch.triangles=1;
    builder.append(StateUpdate{F::Raster,0,D3DRS_ALPHAREF,127});
    for (unsigned i=0;i<19;++i) {
        batch.start=i;
        builder.append(batch);
    }
    // A restore after the last draw wins, including the exact numeric key.
    builder.append(StateUpdate{F::Raster,0,D3DRS_ALPHAREF,0x101});
    builder.append(StateUpdate{F::Sampler,0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR});
    float matrix[16]={};
    for (unsigned i=0;i<16;++i) matrix[i]=float(i+1);
    builder.append(StateUpdate{F::VertexFloat,6,0,4,nullptr,matrix});
    const auto& group=*builder.seal();
    c.failLast=true;
    try {
        fo2guest::executeObjects(&c,group,&checks);
        assert(false);
    } catch (const std::runtime_error&) { assert(c.draws==19); }
    c.failLast=false;
    c.reject=true;
    assert(!fo2guest::executeObjects(&c,group,&checks));
    c.reject=false;
    auto incomplete=group;
    incomplete.uploads.emplace_back();
    try {
        fo2guest::executeObjects(&c,incomplete,&checks);
        assert(false);
    } catch (const std::logic_error&) {}
    assert(!c.bindings && !c.publications && !checks.publications);
    assert(c.live.rs[D3DRS_ALPHAREF]==23 && !c.live.ss[0][D3DSAMP_MINFILTER]);
    assert(fo2guest::executeObjects(&c,group,&checks));
    assert(c.bindings==1 && c.publications==1 && checks.publications==1);
    assert(checks.rasterKeys==1 && checks.samplerKeys==1);
    assert(c.live.rs[D3DRS_ALPHAREF]==0x101 && c.live.pipeline.alpha.reference==1.f/255);
    assert(c.live.ss[0][D3DSAMP_MINFILTER]==D3DTEXF_LINEAR && c.live.pipeline.samplers[0].minLinear);
    float recovered[16]{};
    assert(c.live.readFloats(true,6,recovered,4) && !std::memcmp(matrix,recovered,sizeof matrix));
    const auto draws=c.draws;
    builder.append(StateUpdate{F::Raster,0,D3DRS_ALPHAREF,0});
    assert(fo2guest::executeObjects(&c,*builder.seal(),nullptr));
    assert(c.draws==draws && !c.live.rs[D3DRS_ALPHAREF]);
    fo2guest::GroupBuilder single(false);
    single.append(batch);
    assert(fo2guest::executeObjects(&c,*single.seal(),&checks));
    assert(c.singles==1 && c.publications==2 && c.bindings==2 && checks.publications==1);
}
