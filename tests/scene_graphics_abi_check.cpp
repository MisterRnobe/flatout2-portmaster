#include "../runtime/guest/backend_compat.h"
#include "../runtime/guest/surface_transfer.h"
#include <cassert>
#include <cstddef>
#include <type_traits>

// The lifted game reads these fields directly from guest memory.
using namespace fo2guest::gfx;
static_assert(std::is_standard_layout_v<D3DCAPS9>);
static_assert(offsetof(D3DCAPS9,MaxTextureWidth)==88);
static_assert(offsetof(D3DCAPS9,MaxAnisotropy)==108);
static_assert(offsetof(D3DCAPS9,MaxStreams)==188);
static_assert(offsetof(D3DCAPS9,VertexShaderVersion)==196);
static_assert(offsetof(D3DCAPS9,PixelShaderVersion)==204);
static_assert(offsetof(D3DCAPS9,DeclTypes)==236);
static_assert(offsetof(D3DCAPS9,NumSimultaneousRTs)==240);
static_assert(offsetof(D3DADAPTER_IDENTIFIER9,VendorId)==1064);
static_assert(offsetof(D3DADAPTER_IDENTIFIER9,WHQLLevel)==1096);
static_assert(offsetof(D3DSURFACE_DESC,Width)==24);
static_assert(offsetof(D3DVERTEXELEMENT9,UsageIndex)==7);
static_assert(FAILED(D3DERR_INVALIDCALL) && SUCCEEDED(D3D_OK));
static_assert(D3DFMT_DXT1==0x31545844 && D3DFMT_A8R8G8B8==21);

int main() {
    fo2render::Image view{};
    view.width=32;
    view.height=16;
    RECT rect{1,2,9,6};
    assert((fo2guest::transferBox(&rect,view)==fo2render::SurfaceTransfer::Box{1,2,8,4}));
    rect.left=-1;
    assert(fo2guest::transferBox(&rect,view)==fo2render::SurfaceTransfer::Box{});
}
