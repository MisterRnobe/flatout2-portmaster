#include "../runtime/render/resource_bindings.h"
#include <cassert>

int main() {
    using namespace fo2render;
    ResourceBindings bindings;
    auto image=std::make_shared<Image>();
    auto mip=std::make_shared<Image>();
    mip->parent=image;
    bindings.colorTarget=mip;
    bindings.depthTarget=std::make_shared<Image>();
    bindings.sampled[0]={image,true,false};
    assert(bindings.sampled[0].aliases(mip));
    assert(!bindings.sampled[0].aliases(bindings.depthTarget));
    assert(!bindings.sampled[1].aliases({}));
    auto sibling=std::make_shared<Image>();
    sibling->parent=image;
    bindings.sampled[1]={sibling,true,false};
    assert(bindings.sampled[1].aliases(mip) && bindings.sampled[1].aliases(image));

    bindings.vertices[0]={std::make_shared<Buffer>(),true};
    bindings.vertices[2]={std::make_shared<Buffer>(),false};
    bindings.offsets[0]=16;
    bindings.strides[0]=24;
    bindings.rates[0]={7,0};
    bindings.rates[2]={0,3};
    bindings.indexBuffer=std::make_shared<Buffer>();
    bindings.indexBytes=4;
    Draw draw;
    bindings.bindTargets(draw);
    bindings.bindGeometry(draw);
    auto geometry=bindings.materialGeometry(true);
    assert(!bindings.materialGeometry(false).indices);
    bindings={};
    assert(draw.color==mip && draw.depth && draw.streams[2]);
    assert(draw.instanceCount==7 && draw.perInstanceMask==4 && draw.stepRates[2]==3);
    assert(draw.indices && draw.indices==geometry.indices && draw.indexSize==4);
    assert(draw.streams[0] && draw.streams[0]==geometry.vertices);
    assert(geometry.offset==16 && geometry.stride==24 && geometry.indexBytes==4);
}
