#include "../runtime/compat/render_state.h"
#include "../runtime/scene/frontend.h"
#include <cassert>

using namespace fo2render;
using namespace fo2scene;

// A backend with no native graphics handles.
struct TestState : RenderState {
    unsigned updates=0;
    void renderValue(unsigned key,unsigned v) { rs[key]=v; }
    void samplerValue(unsigned slot,unsigned key,unsigned v) { ss[slot][key]=v; }
    void updateProperties(bool vertex,unsigned first,const float* rows,unsigned count) {
        assert(vertex && first==255 && count==1 && rows[0]==5);
        ++updates;
    }
};

int main() {
    StateRecorder<TestState> context;
    using F=StateField;
    Viewport live{0,0,320,240}, next{0,0,1024,768};
    assert(context.applyValue({F::Viewport,0,0,0,nullptr,&live}));
    TransformMatrix scale{};
    scale.m[0][0]=2;
    TransformMatrix translate{};
    translate.m[0][3]=7;
    assert(context.applyValue({F::Transform,0,4,0,nullptr,&scale}));
    assert(context.begin());
    assert(!context.begin());
    assert(context.applyValue({F::MultiplyTransform,0,4,0,nullptr,&translate}));
    assert(context.target().transforms.at(4).m[0][3]==14);
    assert(context.state.transforms.at(4).m[0][3]==0);
    assert(context.applyValue({F::Viewport,0,0,0,nullptr,&next}));
    assert(context.target().viewport.width==1024 && context.state.viewport.width==320);
    assert(context.applyValue({F::Raster,0,255,42}));
    assert(context.target().rs[255]==42 && context.recordMask.rs[255]);
    assert(!context.applyValue({F::Raster,0,256,42}));
    assert(!context.applyValue({F::Sampler,16,0,1}));
    assert(context.applyValue({F::TextureStage,7,32,1}));
    assert(!context.applyValue({F::TextureStage,8,32,1}));
    assert(!context.applyValue({F::TextureStage,7,33,1}));
    float rows[4]={5,6,7,8};
    assert(!context.applyValue({F::VertexFloat,255,0,2,nullptr,rows}));
    assert(context.applyValue({F::VertexFloat,255,0,1,nullptr,rows}));
    assert(context.recordMask.vf.count()==1 && context.recordMask.vf[255]);
    assert(context.target().updates==1 && context.state.updates==0);
    assert(context.allMask(StateScope::Pixel).pf.all());
    assert(!context.allMask(StateScope::Pixel).viewport);
    assert(context.allMask(StateScope::Vertex).viewport);
    assert(context.allMask(StateScope::Vertex).pf.none());

    DrawState state;
    Draw draw;
    draw.color=std::make_shared<Image>();
    state.layout.fields={{0,0,Element::Float3,VertexSemantic::Position},
                         {0,12,Element::Float2,VertexSemantic::TexCoord}};
    state.strides[0]=20;
    state.pipeline.raster.depthOn=true;
    state.pipeline.raster.depthWrite=true;
    state.pipeline.raster.blendOn=false;
    MaterialRoutes routes{true,true,true,true,true};
    MaterialBatch batch{};
    batch.program=GroupProgram::Texture;
    float clip[16]={};
    MaterialSelector selector(state,batch,draw,clip,routes,false,true,true,true,false);
    auto choice=selector.select();
    assert(choice.lit==LitMaterial::Texture && choice.inputs().sampled==1);
    assert(selector.identify().empty());
    routes.lit=false;
    assert(selector.select().empty());
    routes.lit=true;
    state.strides[0]=24;
    assert(selector.select().empty());
    batch.program=GroupProgram::Unknown;
    assert(selector.select().empty());
    // Camera overlays are independent of reflection mode. A ray-only
    // collection or a perspective object sharing the program is not HUD.
    MaterialSelector rt(state,batch,draw,clip,routes,true,true,true,true,false);
    MaterialSelector rays(state,batch,draw,clip,routes,true,true,true,true,true);
    MaterialSelector menu(state,batch,draw,clip,routes,true,true,false,true,false);
    batch.program=GroupProgram::DefaultStatic;
    state.layout.fields={{0,0,Element::Float3,VertexSemantic::Position},
                         {0,12,Element::Color,VertexSemantic::Color},
                         {0,16,Element::Float2,VertexSemantic::TexCoord}};
    state.vertexProgram={0xe539ac0c9672e9baull,84};
    state.pixelProgram={0x12ac2783e5b09938ull,32};
    draw.depth=std::make_shared<Image>();
    clip[15]=1;
    assert(selector.select().screen==Overlay::Modulate);
    assert(rt.select().screen==Overlay::Modulate && rt.identify().screen==Overlay::Modulate);
    assert(rays.select().empty() && rays.identify().empty() && menu.select().empty());
    clip[14]=1;
    assert(rt.select().empty());
    clip[14]=0;
    draw.raster.stencilOn=true;
    assert(rt.select().empty());
    draw.raster.stencilOn=false;
    draw.depth.reset();
    assert(rt.select().empty());
    draw.color->width=draw.color->height=16;
    batch.program=GroupProgram::Visibility;
    state.vertexProgram={0x89c0c132d0ba3e6full,60};
    state.pixelProgram={0x2840df38f6960ecaull,20};
    assert(rt.select().screen==Overlay::Visibility && rt.identify().screen==Overlay::Visibility);
    assert(menu.select().screen==Overlay::Visibility && rays.select().empty());
    // A pixel signature alone cannot authorize a projected pass.
    batch={0,1,0,2};
    state.viewport=live;
    state.vertexProgram={};
    state.pixelProgram={0x10ded902ac423d66ull,44};
    state.strides[0]=24;
    state.layout.fields={{0,0,Element::Float4,VertexSemantic::ScreenPosition},
                         {0,16,Element::Float2,VertexSemantic::TexCoord}};
    assert(selector.select().empty() && selector.identify().empty());
    batch.program=GroupProgram::PostLuma;
    assert(selector.select().screen==Overlay::PostLuma && selector.select().inputs().sampled==1);
    assert(rays.select().empty());
    state.vertexProgram={1,4};
    assert(selector.select().empty());
    state.vertexProgram={};
    batch.program=GroupProgram::PostRemap;
    assert(selector.select().inputs().sampled==3);
    batch.program=GroupProgram::PostBox;
    assert(selector.select().empty());
    for (unsigned i=1;i<4;++i)
        state.layout.fields.push_back({0,uint16_t(16+8*i),Element::Float2,VertexSemantic::TexCoord,uint8_t(i)});
    assert(selector.select().empty());
    batch.program=GroupProgram::PostThreshold;
    assert(selector.select().inputs().sampled==1);
    batch.program=GroupProgram::PostBox;
    state.strides[0]=48;
    batch.triangles=22;
    assert(selector.select().inputs().sampled==15);
    state.layout.fields[4].index=2;
    assert(selector.select().empty());
    assert(frontendMaterial(FrontendPass::Paint).pass==VehiclePass::FadedPaint);
    assert(frontendMaterial(FrontendPass::Glass).pass==VehiclePass::Glass);
    assert(frontendMaterial(FrontendPass::Color).inputs().sampled==0);
    assert(frontendMaterial(FrontendPass::Modulate).inputs().allowUnbound==1);
    assert(frontendMaterial(FrontendPass::None).empty());
}
