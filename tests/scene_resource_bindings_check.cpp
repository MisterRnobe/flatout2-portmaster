#include "../runtime/render/resource_bindings.h"
#include "../runtime/scene/submission.h"
#include <cassert>

int main() {
    using namespace fo2render;
    SceneImages queued;
    std::weak_ptr<Image> original;
    {
        SceneImages source;
        source.base=source.detail=std::make_shared<Image>();
        original=source.base;
        source.body[0]=source.base;
        source.body[1]=source.body[2]=std::make_shared<Image>();
        queued=source;
        source.base=std::make_shared<Image>();
        assert(source.base!=queued.base);
    }
    assert(!original.expired() && queued.base==original.lock());
    assert(queued.detail==queued.base && queued.body[0]==queued.base);
    assert(queued.body[1] && queued.body[1]==queued.body[2]);
    queued={};
    assert(original.expired());
    fo2scene::Resources registry;
    auto submit=[&](uint32_t key) {
        fo2scene::Packet packet;
        packet.material.baseColor=key;
        packet.material.surface.layered=true;
        packet.material.damage=2;
        packet.material.cubes={3,4};
        fo2scene::Item item{};
        item.mesh={3,1,36,1,1,0,5,6,0,fo2scene::identity};
        item.mesh.uvOffset=28;
        item.vertex=registry.get(5,false);
        item.index=registry.get(6,true);
        assert(item.valid());
        packet.items.push_back(std::move(item));
        return fo2scene::Submission::resolve(std::move(packet),registry);
    };
    Bytes vertices(5*36,13);
    uint16_t indices[]={1,2,3};
    registry.upload(5,false,vertices.size(),0,vertices.data(),vertices.size(),false,false);
    registry.upload(6,true,sizeof indices,0,indices,sizeof indices,false,false);
    for (unsigned i=1;i<=3;++i) registry.publishImage(i,std::make_shared<Image>(),i==3);
    auto unlit=[&](unsigned stride,unsigned uv,bool terrain=false) {
        fo2scene::Packet packet;
        packet.material.unlit=true;
        packet.material.baseColor=1;
        if (terrain) packet.material.detail=2;
        fo2scene::Item item{};
        item.mesh={3,1,stride,1,1,0,5,6,0,fo2scene::identity};
        item.mesh.uvOffset=uv;
        item.vertex=registry.get(5,false);
        item.index=registry.get(6,true);
        assert(item.valid());
        packet.items.push_back(std::move(item));
        return fo2scene::Submission::resolve(std::move(packet),registry);
    };
    {
        auto screen=unlit(20,12);
        assert(screen && screen->material.unlit && screen->images.base==registry.image(1));
        assert(!unlit(20,8) && !unlit(24,12) && !unlit(20,12,true));
    }
    assert(!submit(1)); // missing reflection cube
    registry.publishImage(4,std::make_shared<Image>(),false);
    assert(!submit(1)); // 2D image in a cube slot
    registry.publishImage(4,std::make_shared<Image>(),true);
    assert(!submit(3));
    auto batch=submit(1);
    assert(batch && batch->images.body[2]==registry.image(4,true));
    auto target=std::make_shared<Image>();
    assert(!batch->aliases(target) && batch->aliases(batch->images.base));
    target->parent=batch->images.base;
    assert(batch->aliases(target));
    target->parent=batch->images.body[2];
    assert(batch->aliases(target));
    auto shadows=std::make_shared<fo2scene::ShadowView>();
    shadows->leafTextures[0]=std::make_shared<Image>();
    batch->shadow=shadows;
    assert(batch->aliases(shadows->leafTextures[0]));
    auto& frozen=batch->items.front();
    assert(!frozen.mesh.vb && !frozen.mesh.ib && frozen.first()==2 && frozen.valid());
    std::weak_ptr<Image> old=batch->images.base;
    registry.retire(1);
    assert(!submit(1));
    registry.publishImage(1,std::make_shared<Image>(),false);
    vertices[72]=19;
    registry.upload(5,false,vertices.size(),0,vertices.data(),vertices.size(),false,false);
    auto next=submit(1);
    registry.clear();
    assert(next && next->images.base!=batch->images.base && old.lock()==batch->images.base);
    assert(next->items.front().vertices()[72]==19 && frozen.vertices()[72]==13);
    batch.reset();
    assert(old.expired());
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
