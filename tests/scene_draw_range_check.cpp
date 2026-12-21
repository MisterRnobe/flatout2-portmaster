#include "../runtime/guest/draw_range.h"
#include <cassert>
#include <type_traits>

int main() {
    using namespace fo2render;
    using namespace fo2guest;
    static_assert(std::is_trivially_copyable_v<DrawRange> && sizeof(DrawRange)<=32);
    DrawRange r;
    const unsigned counts[]={0,7,14,8,21,9,9};
    const Primitive modes[]={Primitive::Points,Primitive::Points,Primitive::Lines,Primitive::LineStrip,
                             Primitive::Triangles,Primitive::TriangleStrip,Primitive::Triangles};
    for (unsigned i=1;i<=6;++i) {
        assert(drawRange(i,19,7,-4,true,r));
        assert(r.start==19 && r.base==-4 && r.indexed && r.count==counts[i]);
        assert(r.primitive==modes[i] && r.fan==(i==6));
        assert(drawRange(i,0,0,-1,false,r) && !r.count && !r.base && !r.indexed);
    }
    assert(!drawRange(0,0,1,0,false,r));
    assert(!drawRange(7,0,1,0,false,r));
    assert(!drawRange(4,0,UINT32_MAX/3+1,0,true,r));
    assert(!drawRange(5,UINT32_MAX-2,1,0,false,r));
    assert(!drawRange(6,0,UINT32_MAX/3+1,0,false,r));
    assert(drawRange(4,0,2,0,true,r));
    assert(inlineGeometry(r,24,5,2) && r.vertexBytes==120 && r.indexBytes==12);
    assert(inlineGeometry(r,24,5,4) && r.indexBytes==24);
    assert(!inlineGeometry(r,0,5,2));
    assert(!inlineGeometry(r,24,5,1));
    assert(!inlineGeometry(r,24,uint64_t(UINT32_MAX)+1,2));
    assert(drawRange(1,0,UINT32_MAX,0,true,r));
    assert(!inlineGeometry(r,24,1,4));
    assert(drawRange(5,0,3,0,false,r));
    assert(inlineGeometry(r,32,r.count,0) && r.vertexBytes==160 && r.indexBytes==0);
    assert(!inlineGeometry(r,32,r.count,2));
}
