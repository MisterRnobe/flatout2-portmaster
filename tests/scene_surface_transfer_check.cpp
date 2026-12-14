#include "../runtime/render/frame_commands.h"
#include <cassert>
#include <type_traits>

int main() {
    using namespace fo2render;
    using Kind=SurfaceTransfer::Kind;
    static_assert(std::is_trivially_copyable_v<SurfaceTransfer>);
    Image src,dst;
    src.width=8;src.height=4;
    dst.width=16;dst.height=8;
    SurfaceTransfer t{Kind::Upload,false,{2,1,6,3},{10,5,6,3}};
    assert(t.valid(src,dst));
    t.destination[0]=11;
    assert(!t.valid(src,dst));
    t.destination={0,0,16,8};
    assert(!t.valid(src,dst));
    t.kind=Kind::Blit;
    assert(t.valid(src,dst));
    t.source[0]=UINT32_MAX;
    assert(!t.valid(src,dst));
    t.source={0,0,UINT32_MAX,1};
    assert(!t.valid(src,dst));
    t.source={0,0,1,0};
    assert(!t.valid(src,dst));
    t={Kind::Readback};
    assert(!t.valid(src,dst));
    dst.width=8;dst.height=4;
    assert(t.valid(src,dst));
    dst.depth=true;
    assert(!t.valid(src,dst));
}
