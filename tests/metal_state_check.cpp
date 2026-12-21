#include "../runtime/d3d9_metal/metal_context.h"
#include "../runtime/render/display.h"
#include "../runtime/d3d9_metal/texture_input.h"
#include "../runtime/guest/program_input.h"
#include <cassert>
#include <cstdlib>

// Applying material state should never need a GPU or a window.
namespace fo2render {
DisplayProfile displayProfile() { std::abort(); }
void Renderer::wait() { std::abort(); }
void Renderer::resize(uint32_t,uint32_t) { std::abort(); }
void Renderer::clear(const std::shared_ptr<Image>&,const std::shared_ptr<Image>&,
                     uint32_t,const float*,float,uint32_t,const uint32_t*) { std::abort(); }
TexturePolicy Renderer::texturePolicy() const { std::abort(); }
}

static void checkNativeOwnership() {
    using namespace fo2guest::gfx;
    auto session=std::make_shared<fo2metal::RenderContext>(nullptr);
    std::weak_ptr<fo2render::CommandContext> live=session;
    auto snapshot=backendAllocateSnapshot(session.get());
    session.reset();
    assert(!live.expired());
    snapshot.reset();
    assert(live.expired());

    fo2render::CommandContext unrelated;
    try {
        backendAllocateSnapshot(&unrelated);
        assert(false);
    } catch (const std::invalid_argument&) {}

    auto texture=fo2metal::makeTexture(4,4,1,1,D3DFMT_A8R8G8B8,0,D3DPOOL_MANAGED,nullptr);
    auto mip=std::make_shared<fo2metal::SurfaceStorage>(texture);
    std::weak_ptr<BackendTexture> parent=texture;
    std::weak_ptr<BackendSurface> view=mip;
    auto pinnedTexture=pinStorage<BackendTexture>(texture.get());
    auto pinnedView=pinStorage<BackendSurface>(mip.get());
    texture.reset();
    mip.reset();
    assert(pinnedView==view.lock() && pinnedTexture==parent.lock());
    pinnedTexture.reset();
    assert(!parent.expired());
    pinnedView.reset();
    assert(view.expired() && parent.expired());
    assert(!pinStorage<BackendSurface>(nullptr));
}

static void checkVertexFormats() {
    using namespace fo2guest::gfx;
    for (auto position : {D3DFVF_XYZ,D3DFVF_XYZRHW})
        for (unsigned flags=0;flags<16;++flags)
            for (unsigned count=0;count<=8;++count) {
                const uint32_t f=position|(flags<<4)|(count<<8)|0xe4e40000u;
                const auto expected=fo2guest::program::nativeLayout(fo2guest::program::fvfElements(f));
                const auto actual=fo2render::decodeVertexFormat(f);
                assert(actual.size()==expected.size());
                for (unsigned i=0;i<actual.size();++i) {
                    const auto& field=expected.fields[i];
                    assert(actual.matches(i,field.offset,field.type,field.semantic,field.index));
                }
            }
}

static void checkStateReplay() {
    checkVertexFormats();
    using namespace fo2guest::gfx;
    using namespace fo2render;
    using F=StateField;
    auto session=std::make_shared<fo2metal::RenderContext>(nullptr);
    auto* context=session.get();
    auto& state=context->state;
    initializeState(state,true);
    assert(state.pipeline.raster.depthOn && state.pipeline.raster.depthWrite);
    assert(!state.pipeline.samplers[2].minLinear);
    assert(attachmentDescriptor(D3DFMT_UNKNOWN,false).encoding==PixelEncoding::BGRA8);
    assert(attachmentDescriptor(D3DFMT_D24S8,true).depth);
    assert(decodeVertexFormat(0).size()==0);
    assert(decodeVertexFormat(D3DFVF_XYZ | (9u<<D3DFVF_TEXCOUNT_SHIFT)).size()==0);
    auto block=backendAllocateSnapshot(context);
    backendStateBlock(context,nullptr,BlockAction::Begin);
    Viewport viewport{3,5,320,180,0,1};
    backendApplyState(context,{F::Viewport,0,0,0,nullptr,&viewport});
    backendApplyState(context,{F::VertexFormat,0,0,D3DFVF_XYZ | D3DFVF_DIFFUSE});
    backendApplyState(context,{F::Sampler,2,D3DSAMP_MINFILTER,D3DTEXF_LINEAR});
    backendStateBlock(context,block.get(),BlockAction::Finish);
    assert(!state.pipeline.samplers[2].minLinear && state.layout.size()==0);
    backendApplyState(context,{F::Raster,0,D3DRS_ZENABLE,0});
    backendStateBlock(context,block.get(),BlockAction::Apply);
    assert(state.viewport.x==3 && state.viewport.width==320 && state.layout.size()==2);
    assert(state.pipeline.samplers[2].minLinear && !state.pipeline.raster.depthOn);
    backendApplyState(context,{F::VertexFormat,0,0,D3DFVF_XYZ});
    backendStateBlock(context,block.get(),BlockAction::Capture);
    backendApplyState(context,{F::VertexFormat,0,0,0});
    backendApplyState(context,{F::Raster,0,D3DRS_ZENABLE,1});
    backendStateBlock(context,block.get(),BlockAction::Apply);
    assert(state.layout.size()==1 && state.fvf==D3DFVF_XYZ && state.pipeline.raster.depthOn);
}

int main() {
    checkStateReplay();
    checkNativeOwnership();
    using namespace fo2guest::gfx;
    using F=fo2render::StateField;
    fo2metal::RenderContext context(nullptr);
    auto original=fo2metal::makeTexture(4,4,1,1,D3DFMT_A8R8G8B8,0,D3DPOOL_MANAGED,nullptr);
    std::weak_ptr<void> texture=original;
    backendApplyState(&context,{F::Texture,0,0,0,original.get()});
    backendApplyState(&context,{F::Sampler,0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR});
    auto* material=backendCreateMaterialBindings(1,{},{0xffff0101,0xffff});
    backendMaterialBindings(&context,material,false);
    original.reset();
    auto programs=backendMaterialPrograms(material);
    auto program=pinStorage<BackendPipelineResource>(programs.pixel);
    const fo2render::StateUpdate writes[]={
        {F::Texture,0}, {F::Sampler,0,D3DSAMP_MINFILTER,D3DTEXF_POINT},
        {F::Sampler,1,D3DSAMP_MINFILTER,D3DTEXF_POINT}, {F::PixelProgram,0,0,0,programs.pixel}
    };
    backendMaterialPass(&context,{writes,4});
    assert(!texture.expired() && !context.state.textures[0]);
    backendMaterialBindings(&context,material,true);
    backendDestroyMaterialBindings(material);
    assert(program && program.get()==programs.pixel);
    program.reset();
    BackendBinding binding;
    assert(backendReadBinding(&context,{F::Texture},binding) && binding.texture==texture.lock());
    assert(backendReadBinding(&context,{F::PixelProgram},binding) && binding.pipeline.get()==programs.pixel);
    uint32_t value=0;
    assert(backendReadState(&context,{F::Sampler,0,D3DSAMP_MINFILTER},&value) && value==D3DTEXF_LINEAR);
    assert(backendReadState(&context,{F::Sampler,1,D3DSAMP_MINFILTER},&value) && value==D3DTEXF_POINT);
    assert(context.state.pipeline.samplers[0].minLinear && !context.state.pipeline.samplers[1].minLinear);
    backendApplyState(&context,{F::Texture,0});
    assert(texture.expired());
}
