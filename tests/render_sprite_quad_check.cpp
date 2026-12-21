#include "../runtime/render/sprite_quad.h"
#include <cassert>
#include <random>
using namespace fo2render;
int main() {
    Draw d;
    d.vs=std::make_shared<Shader>();
    d.vs->quadVariant=std::make_shared<Shader>();
    d.streams[0]=std::make_shared<Buffer>();
    d.streams[0]->streamed=true;
    d.origin=Draw::Origin::Scene;
    d.streamKind=Draw::StreamKind::Sprites;
    d.indices=std::make_shared<Buffer>();
    d.strides[0]=24;
    d.attributes={{0,0,0,Element::Float3},{2,0,12,Element::Color},{3,0,16,Element::Float2}};
    d.baseVertex=2;
    d.offsets[0]=4;
    auto& data=d.streams[0]->bytes;
    data.resize(52+96*256);
    size_t start=0;
    assert(spriteQuadRange(d,data.size(),start) && start==52);
    assert(!spriteQuadRange(d,data.size()-1,start));
    d.streamKind=Draw::StreamKind::Overlay;
    assert(!spriteQuadRange(d,data.size(),start));
    d.streamKind=Draw::StreamKind::Sprites;
    d.baseVertex=-1;
    assert(!spriteQuadRange(d,data.size(),start));
    std::mt19937 rng(15);
    auto src=data.data()+52;
    const auto size=data.size()-52;
    for (size_t i=0;i<size;i+=96) {
        uint32_t v[4][6];
        for (auto& vertex:v) for (auto& x:vertex) x=rng();
        v[3][3]=v[2][3]=v[1][3]=v[0][3];
        v[3][4]=v[0][4]; v[1][4]=v[2][4];
        v[1][5]=v[0][5]; v[3][5]=v[2][5];
        std::memcpy(src+i,v,96);
    }
    assert(SpriteQuad::compatible(src,size));
    std::vector<SpriteQuad> packed(256);
    SpriteQuad::pack(reinterpret_cast<uint8_t*>(packed.data()),src,size);
    for (size_t i=0;i<packed.size();++i) for (size_t j=0;j<4;++j) {
        const auto& q=packed[i];
        auto v=src+i*96+j*24;
        assert(!std::memcmp(q.positions[j],v,12));
        assert(!std::memcmp(&q.bgra,v+12,4));
        assert(!std::memcmp(&q.uv[j==1 || j==2][0],v+16,4));
        assert(!std::memcmp(&q.uv[j>>1][1],v+20,4));
    }
    for (size_t i=12;i<24;i++) {
        src[size-24+i]^=1;
        assert(!SpriteQuad::compatible(src,size));
        src[size-24+i]^=1;
    }
}
