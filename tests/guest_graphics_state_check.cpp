#include "../runtime/guest/graphics_state.h"
#include <cassert>

// Minimal owner slots for instantiating the actual state-block recorder.
struct BlockState : fo2guest::gfx::GraphicsState {
    std::array<int,16> textures{},streams{};
    int vs=0,ps=0,declaration=0,indices=0;
    void textureSlot(unsigned,int) {}
    void streamSlot(unsigned,int,unsigned,unsigned) {}
    void streamRate(unsigned,unsigned) {}
    void vertexSlot(int) {}
    void pixelSlot(int) {}
    void indexSlot(int) {}
};

static void checkFloatBlock() {
    using namespace fo2render;
    BlockState original,other;
    StateMask mask;
    mask.vf.set(6).set(7).set(8).set(64);
    mask.pf.set(2).set(3).set(255);
    float input[12]={1,2,3,4,5,6,7,8,9,10,11,12};
    original.updateProperties(true,6,input,3);
    original.updateProperties(true,64,input,1);
    original.updateProperties(false,2,input,2);
    original.updateProperties(false,255,input+8,1);
    StateEdits<BlockState> block;
    block.initialize(original,mask);
    other.updateProperties(true,9,input,1);
    block.applyTo(other);
    float result[16]{};
    assert(other.readFloats(true,6,result,4) && !std::memcmp(input,result,sizeof input));
    assert(result[12]==1 && other.properties.waves[0]==1);
    assert(other.readFloats(false,255,result,1) && result[3]==12);
    other.updateProperties(true,64,input+4,1);
    other.updateProperties(false,2,input+4,2);
    block.captureFrom(other);
    other={};
    block.applyTo(original);
    assert(original.properties.waves[0]==5 && original.properties.bones[(64-37)*4]==5);
    assert(original.readFloats(false,2,result,2) && !std::memcmp(input+4,result,32));
    assert(original.readFloats(true,9,result,1) && result[0]==0);
}

int main() {
    checkFloatBlock();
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
    const AddressMode modes[]={AddressMode::ClampToEdge,AddressMode::Repeat,
        AddressMode::MirrorRepeat,AddressMode::ClampToEdge,AddressMode::ClampToBorder,
        AddressMode::MirrorClamp,AddressMode::ClampToEdge};
    for (unsigned i=0;i<7;++i) {
        assert(context.applyValue({F::Sampler,2,D3DSAMP_ADDRESSU,i}));
        assert(context.state.ss[2][D3DSAMP_ADDRESSU]==i);
        assert(live.samplers[2].address[0]==modes[i]);
    }
    Draw draw{};
    assert(context.applyValue({F::Raster,0,D3DRS_ALPHATESTENABLE,1}));
    assert(context.applyValue({F::Raster,0,D3DRS_FOGENABLE,1}));
    assert(context.applyValue({F::Raster,0,D3DRS_FOGCOLOR,0xff804020}));
    for (unsigned i=1;i<=8;++i) {
        assert(context.applyValue({F::Raster,0,D3DRS_ALPHAFUNC,i}));
        assert(context.applyValue({F::Raster,0,D3DRS_FOGTABLEMODE,i%4}));
        live.bindRaster(draw);
        const auto& fx=draw.effects;
        assert(fx[0]==1 && fx[1]==i && fx[2]==1 && fx[3]==1 && fx[4]==i%4);
        assert(fx[8]==128.f/255 && fx[9]==64.f/255 && fx[10]==32.f/255);
    }
    assert(context.state.rs[D3DRS_SRCBLEND]==D3DBLEND_SRCALPHA);
    assert(live.raster.src==Blend::SrcAlpha && live.raster.dst==Blend::InvSrcAlpha);
    assert(live.raster.depthOn && live.alpha.reference==1.f);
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
