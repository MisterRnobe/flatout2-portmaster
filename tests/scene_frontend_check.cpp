#include "../runtime/scene/frontend.h"
#include <cassert>

int main() {
    using namespace fo2render;
    using namespace fo2scene;
    DrawState s;
    s.vertexProgram={0xe539ac0c9672e9baull,84};
    s.pixelProgram={0x12ac2783e5b09938ull,32};
    s.layout.fields={{0,0,Element::Float3,VertexSemantic::Position},
                     {0,12,Element::Color,VertexSemantic::Color},
                     {0,16,Element::Float2,VertexSemantic::TexCoord}};
    s.colorTarget=std::make_shared<Image>();
    s.sampled[0].image=std::make_shared<Image>();
    s.vertices[0].data=std::make_shared<Buffer>();
    s.vertices[0].data->bytes.resize(24*5);
    s.strides[0]=24;
    s.offsets[0]=24;
    s.indexBuffer=std::make_shared<Buffer>();
    s.indexBuffer->bytes.resize(16);
    s.indexBytes=2;
    s.viewport={0,0,1920,1080};
    s.pipeline.raster.blendOn=true;
    s.pipeline.srgbMask=1;
    float clip[16]={};
    clip[15]=1;
    DrawRange r{Primitive::Triangles,2,6,0,true};
    Draw d;
    assert(prepareFrontend(s,clip,r,d)==FrontendPass::Modulate);
    assert(d.origin==Draw::Origin::Scene && d.indices==s.indexBuffer && d.indexStart==2);
    assert(d.textures[0]==s.sampled[0].image && d.textureSrgbMask==1);
    assert(!d.depth && d.raster.blendOn && d.raster.viewport[2]==1920);
    assert(d.offsets[0]==24 && d.count==6 && !d.hudBoundary);
    auto select=[&] { Draw next;return prepareFrontend(s,clip,r,next); };
    r.start=UINT32_MAX;
    assert(select()==FrontendPass::None);
    r={Primitive::TriangleStrip,0,4};
    assert(select()==FrontendPass::Modulate);
    {
        auto saved=s;
        s.vertexProgram={0xa98a38246889657eull,96};
        s.pixelProgram={0x7e93d926fe2421f8ull,56};
        s.sampled[1].image=std::make_shared<Image>();
        assert(select()==FrontendPass::None);
        s.depthTarget=std::make_shared<Image>();
        assert(select()==FrontendPass::Flare);
        s.sampled[1].image=s.colorTarget;
        assert(select()==FrontendPass::None);
        s.sampled[1].image=std::make_shared<Image>();
        s.strides[0]=28;
        s.offsets[0]=0;
        s.layout.fields[1]={0,12,Element::Float2,VertexSemantic::TexCoord};
        s.layout.fields[2]={0,20,Element::Float2,VertexSemantic::TexCoord,1};
        s.vertexProgram={0x4743c644fa6274c5ull,84};
        s.pixelProgram={0x91e5412692f751b8ull,52};
        assert(select()==FrontendPass::Masked);
        s.layout.fields[2].index=0;
        assert(select()==FrontendPass::None);
        s=saved;
    }
    r.start=1;
    assert(select()==FrontendPass::None);
    r.start=0;
    clip[14]=1;
    assert(select()==FrontendPass::None);
    clip[14]=0;
    s.pipeline.raster.stencilOn=true;
    assert(select()==FrontendPass::None);
    s.pipeline.raster.stencilOn=false;
    s.pixelProgram.bytes++;
    assert(select()==FrontendPass::None);
    s.pixelProgram.bytes--;
    s.sampled[0].image=s.colorTarget;
    assert(select()==FrontendPass::None);
    s.sampled[0]={};
    s.sampled[0].unresolved=true;
    assert(select()==FrontendPass::None);
    s.sampled[0]={};
    assert(select()==FrontendPass::Modulate);
    s.layout.fields.pop_back();
    assert(select()==FrontendPass::None);
    s.vertexProgram={0x488d873fd27d9afdull,60};
    s.pixelProgram={0x3db0c8705d775f5dull,20};
    assert(select()==FrontendPass::Color);
    s.vertices[0].data->bytes.resize(256);
    s.strides[0]=32;
    s.layout.fields={{0,0,Element::Float3,VertexSemantic::Position},
                     {0,12,Element::Float3,VertexSemantic::Normal},
                     {0,24,Element::Float2,VertexSemantic::TexCoord}};
    s.vertexProgram={0xa345e42ad3d8a7a9ull,232};
    s.pixelProgram={0xa1bf771791afdcf0ull,104};
    s.pipeline.raster.blendOn=false;
    s.sampled[0].image=std::make_shared<Image>();
    s.sampled[1].image=std::make_shared<Image>();
    s.sampled[1].image->faces=6;
    assert(select()==FrontendPass::None);
    s.depthTarget=std::make_shared<Image>();
    assert(select()==FrontendPass::Diffuse);
    {
        auto saved=s;
        s.vertexProgram={0x87fc13fe2e2379a1ull,364};
        s.pixelProgram={0x63b1785cf7f3ea6full,84};
        s.pipeline.raster.depthOn=s.pipeline.raster.depthWrite=true;
        assert(select()==FrontendPass::None);
        s.pipeline.raster.blendOn=true;
        s.sampled[0]={};
        Draw glass;
        assert(prepareFrontend(s,clip,r,glass)==FrontendPass::Glass);
        assert(glass.depth==s.depthTarget && glass.raster.depthWrite && glass.raster.blendOn);
        assert(!glass.textures[0] && glass.textures[1]==s.sampled[1].image);
        s.sampled[1]=saved.sampled[0];
        assert(select()==FrontendPass::None);
        s.sampled[1]=saved.sampled[1];
        s.vertexProgram.bytes--;
        assert(select()==FrontendPass::None);
        s=saved;
    }
    s.strides[0]=36;
    s.layout.fields[2]={0,24,Element::Color,VertexSemantic::Color};
    s.layout.fields.push_back({0,28,Element::Float2,VertexSemantic::TexCoord});
    s.vertexProgram={0x9a37acc8fb764662ull,508};
    s.pixelProgram={0xab68ec1bcbff82bfull,212};
    assert(select()==FrontendPass::None);
    s.sampled[2]=s.sampled[0];
    s.sampled[3]=s.sampled[1];
    Draw car;
    assert(prepareFrontend(s,clip,r,car)==FrontendPass::Paint);
    assert(car.depth==s.depthTarget && !car.raster.blendOn && car.textures[3]==s.sampled[3].image);
    s.sampled[3]=s.sampled[0];
    assert(select()==FrontendPass::None);
    s.sampled[3]=s.sampled[1];
    s.vertices[0]={};
    assert(select()==FrontendPass::None);
    assert(d.streams[0] && d.textures[0] && d.textures[0]!=s.colorTarget);
}
