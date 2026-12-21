#include "display_queries.h"
#include "frame_submission.h"
#include <cassert>
#include <stdexcept>
#include <string>

static unsigned char bytes[0x900000];
static struct Memory {
    bool writable(uint32_t address,size_t n) { return address<=sizeof bytes && n<=sizeof bytes-address; }
} storage, *memory=&storage;
static void* ptr(uint32_t address,size_t n) {
    assert(memory->writable(address,n));
    return bytes+address;
}
using GuestStop=std::runtime_error;
static auto hex(uint32_t v) { return std::to_string(v); }
fo2render::DisplayProfile fo2render::displayProfile() {
    return {960,540,60,"Test","Test driver","Display",42,2048,16,true,false,true,true};
}
#include "display.inc"

#ifdef CHECK_LIFT
#include "recomp_types.h"
ptrdiff_t g_mem_base=(ptrdiff_t)bytes;
static void checkLift() {
    uint32_t eax=0,ebx=0,ecx=0,edx=0,esi=0,edi=0,esp=0x1000,ebp=0;
    uint32_t _flag_a=0,_flag_b=0,_flag_k=0,_cf=0;
#include "queries.inc"
}
#endif

int main() {
    using namespace fo2guest::gfx;
    assert(fo2_display_count()==1 && fo2_display_mode_count()==1);
    assert(!fo2_display_presentation() && !fo2_display_samples(0) && fo2_display_samples(2));
    assert(!fo2_display_format(D3DFMT_D16,1,2) && fo2_display_format(D3DFMT_D32,1,2));
    assert(fo2_display_format(D3DFMT_DXT1,4,0)==uint32_t(D3DERR_NOTAVAILABLE));
    assert(!fo2_display_format(D3DFMT_DXT2,3,0) && fo2_display_format(D3DFMT_DXT2,3,1));
    assert(!fo2_display_format(D3DFMT_DXT5,5,0) && fo2_display_format(0,1,0));
    constexpr unsigned at=100;
    std::memset(bytes,0xce,1500);
    assert(fo2_display_mode(1,23,at)==uint32_t(D3DERR_INVALIDCALL) && bytes[at]==0xce);
    assert(fo2_display_current(0)==uint32_t(D3DERR_INVALIDCALL));
    assert(!fo2_display_current(at));
    const uint32_t mode[]={960,540,60,22};
    assert(!std::memcmp(bytes+at,mode,16) && bytes[at+16]==0xce);
    assert(!fo2_display_caps(3,1,at));
    D3DCAPS9 caps{};
    std::memcpy(&caps,bytes+at,sizeof caps);
    assert(caps.AdapterOrdinal==3 && caps.DeviceType==1 && caps.MaxTextureWidth==2048);
    assert(caps.MaxAnisotropy==16 && caps.VertexShaderVersion==0xfffe0300u);
    assert(!caps.reserved244[14] && bytes[at+304]==0xce);
    assert(fo2_display_identity(0)==uint32_t(E_POINTER));
    assert(!fo2_display_identity(at));
    D3DADAPTER_IDENTIFIER9 id{};
    std::memcpy(&id,bytes+at,sizeof id);
    assert(id.VendorId==42 && !std::strcmp(id.Description,"Test driver"));
    assert(bytes[at-1]==0xce && bytes[at+1104]==0xce);
    try { fo2_display_caps(0,1,UINT32_MAX-1); assert(false); }
    catch (const GuestStop&) {}
#ifdef CHECK_LIFT
    checkLift();
#endif
}
