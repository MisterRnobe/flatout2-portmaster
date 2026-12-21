#include "../runtime/render/water_draw.h"
#include <cassert>

using namespace fo2render;

static ResolvedObject pool() {
    ResolvedObject object{};
    auto& b=object.bindings;
    b.colorTarget=std::make_shared<Image>();
    b.depthTarget=std::make_shared<Image>();
    b.depthTarget->depth=true;
    for (unsigned i=0;i<4;++i) {
        b.sampled[i].image=std::make_shared<Image>();
        b.sampled[i].image->faces=i<2 ? 1 : 6;
        b.sampled[i].renderTarget=i>=2;
        b.pipeline.samplers[i].lodBias=float(i)+.25f;
    }
    b.pipeline.srgbMask=12;
    b.strides[0]=16;
    b.vertices[0].data=std::make_shared<Buffer>();
    b.vertices[0].data->bytes.resize(64);
    object.range={0,1,0,2};
    object.range.program=fo2scene::GroupProgram::Water;
    auto& m=object.properties;
    m.projectionMatrix={2,0,0,0,0,3,0,0,0,0,1.01f,-1,0,0,1,0};
    m.waterTime[2]=9;
    m.waves[6]=11;
    m.waterFrustum[15]=13;
    return object;
}

int main() {
    WaterDraw input{};
    auto source=pool();
    Draw draw;
    source.bindings.bindTargets(draw);
    std::weak_ptr<Image> sky=source.bindings.sampled[3].image;
    assert(input.prepare(source,draw,DebugView::SSR,true));
    source={};
    assert(draw.debugProjection.valid && draw.waterBasisValid && draw.waterBasis[8]==-1);
    assert(input.parameters.time[2]==9 && input.parameters.waves[1][2]==11 && input.parameters.frustum[3][3]==13);
    assert(input.geometry.bind(draw,input.range) && draw.count==4);
    assert(draw.textureSrgbMask==12 && !sky.expired() && draw.textures[3]==sky.lock());
    for (unsigned i=0;i<4;++i) {
        assert(draw.textures[i]->faces==(i<2 ? 1 : 6));
        assert(draw.samplers[i].lodBias==i+.25f && draw.effects[32+i]==i+.25f);
    }
    source=pool();
    source.bindings.bindTargets(draw);
    assert(input.prepare(source,draw,DebugView::Off,true));
    assert(sky.expired() && !draw.debugProjection.valid && !draw.waterBasisValid);
    assert(input.prepare(source,draw,DebugView::SSRMask,false) && !draw.waterBasisValid);
    source.properties.projectionMatrix={};
    assert(input.prepare(source,draw,DebugView::SSR,true) && !draw.waterBasisValid);
    for (int i=0;i<6;++i) {
        auto invalid=pool();
        auto& b=invalid.bindings;
        switch (i) {
        case 0: b.sampled[0].image.reset(); break;
        case 1: b.sampled[1].renderTarget=true; break;
        case 2: b.sampled[2].image->faces=1; break;
        case 3: b.sampled[3].image->width=2; break;
        case 4: b.colorTarget->parent=b.sampled[2].image; break;
        case 5: b.sampled[1].depthStencil=true; break;
        }
        Draw target;
        b.bindTargets(target);
        assert(!input.prepare(invalid,target,DebugView::SSR,true));
    }
}
