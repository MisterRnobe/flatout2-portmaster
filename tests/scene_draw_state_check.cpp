#include "../runtime/scene/material_bindings.h"
#include <cassert>

int main() {
    using namespace fo2render;
    using namespace fo2scene;
    DrawState state;
    state.viewport={2,4,512,256,0.25f,0.75f};
    state.scissor={-2,4,30,3};
    state.pipeline.raster.depthWrite=false;
    state.pipeline.raster.blendOn=true;
    state.pipeline.alpha.enabled=true;
    state.pipeline.samplers[0].lodBias=-0.25f;
    state.pipeline.srgbMask=1;
    Draw first;
    state.bindRaster(first);
    assert(first.raster.viewport[4]==0.25f && first.raster.viewport[5]==0.75f);
    assert(first.effects[16]==2 && first.effects[17]==4);
    assert(first.effects[20]==1.f/512 && first.effects[21]==-1.f/256);
    assert(first.raster.scissor[0]==0 && first.raster.scissor[2]==32 && first.raster.scissor[3]==0);
    assert(!first.raster.depthWrite && first.raster.blendOn && state.pipeline.alphaTest());
    const auto fade=materialInputs(Overlay::Modulate);
    assert(bindMaterialInputs(state,first,fade));
    assert(!bindMaterialInputs(state,first,materialInputs(Sprite::Modulate)));
    state.sampled[0].unresolved=true;
    assert(!bindMaterialInputs(state,first,fade));
    state.sampled[0]={std::make_shared<Image>()};
    first.color=state.sampled[0].image;
    assert(!bindMaterialInputs(state,first,fade));
    first.color=std::make_shared<Image>();
    assert(bindMaterialInputs(state,first,fade));
    state={};
    Draw second;
    state.bindRaster(second);
    assert(second.effects[20]==1 && second.effects[21]==-1);
    assert(!state.pipeline.alphaTest() && first.effects[0]==1);
    assert(first.textures[0] && first.samplers[0].lodBias==-0.25f && first.textureSrgbMask==1);
    const auto window=materialInputs(VehiclePass::Window);
    assert(!bindMaterialInputs(state,second,window));
    state.sampled[1].image=std::make_shared<Image>();
    state.sampled[1].image->faces=6;
    second.textures[0]=first.textures[0];
    assert(bindMaterialInputs(state,second,window));
    assert(!second.textures[0] && second.textures[1]==state.sampled[1].image);
    assert(!bindMaterialInputs(state,second,materialInputs(LitMaterial::Window)));
    state.sampled[0].unresolved=true;
    assert(!bindMaterialInputs(state,second,window));
}
