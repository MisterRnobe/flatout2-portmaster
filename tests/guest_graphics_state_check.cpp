#include "../runtime/guest/graphics_state.h"
#include <cassert>

int main() {
    using namespace fo2guest::gfx;
    using namespace fo2render;
    StateRecorder<GraphicsState> context;
    using F=StateField;
    assert(context.applyValue({F::Raster,0,D3DRS_SRCBLEND,D3DBLEND_SRCALPHA}));
    assert(context.applyValue({F::Raster,0,D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA}));
    assert(context.applyValue({F::Raster,0,D3DRS_ZENABLE,1}));
    assert(context.applyValue({F::Raster,0,D3DRS_ALPHAREF,255}));
    assert(context.applyValue({F::Sampler,3,D3DSAMP_SRGBTEXTURE,1}));
    assert(context.applyValue({F::Sampler,3,D3DSAMP_MIPFILTER,D3DTEXF_LINEAR}));
    const auto& live=context.state.pipeline;
    assert(context.state.rs[D3DRS_SRCBLEND]==D3DBLEND_SRCALPHA);
    assert(live.raster.src==Blend::SrcAlpha && live.raster.dst==Blend::InvSrcAlpha);
    assert(live.raster.depthOn && live.alphaFog[2]==1.f);
    assert(live.srgbMask==8 && live.samplers[3].mipLinear && live.samplers[3].mipEnabled);
    assert(context.begin());
    assert(context.applyValue({F::Sampler,3,D3DSAMP_MIPFILTER,D3DTEXF_NONE}));
    assert(context.applyValue({F::Sampler,3,D3DSAMP_SRGBTEXTURE,0}));
    assert(context.applyValue({F::Raster,0,D3DRS_ZENABLE,0}));
    assert(!context.target().pipeline.raster.depthOn && live.raster.depthOn);
    assert(!context.target().pipeline.samplers[3].mipEnabled && live.samplers[3].mipEnabled);
    assert(!context.target().pipeline.srgbMask && live.srgbMask==8);
    assert(context.recordMask.ss[3].count()==2 && context.recordMask.rs.count()==1);
}
