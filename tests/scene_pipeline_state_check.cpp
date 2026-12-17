#include "../runtime/render/pipeline_state.h"
#include <cassert>

int main() {
    using namespace fo2render;
    PipelineState state;
    state.raster.src=Blend::SrcAlpha;
    state.raster.dst=Blend::InvSrcAlpha;
    state.raster.blendAlpha=BlendOp::Max;
    state.raster.depthWrite=false;
    state.raster.cull=CullMode::Back;
    state.alpha.reference=0.5f;
    state.samplers[15].lodBias=-0.5f;
    state.srgbMask=1u<<15;
    Draw first;
    first.textureSrgbMask=1;
    first.effects[16]=100;
    state.bindRaster(first);
    state.bindSampler(first,15);
    assert(first.raster.srcAlpha==Blend::SrcAlpha && first.raster.dstAlpha==Blend::InvSrcAlpha);
    assert(first.raster.blendAlpha==BlendOp::Add && !first.raster.depthWrite);
    assert(first.effects[2]==0.5f && first.effects[16]==100 && first.effects[47]==-0.5f);
    assert(first.textureSrgbMask==0x8001);

    state.separateAlpha=true;
    state.raster.cull=CullMode::None;
    state.samplers[15].lodBias=0;
    state.srgbMask=0;
    Draw second;
    second.textureSrgbMask=0x8001;
    state.bindRaster(second);
    state.bindSampler(second,15);
    assert(second.raster.srcAlpha==Blend::One && second.raster.dstAlpha==Blend::Zero);
    assert(second.raster.blendAlpha==BlendOp::Max && second.textureSrgbMask==1);
    assert(first.raster.cull==CullMode::Back && first.samplers[15].lodBias==-0.5f);
}
