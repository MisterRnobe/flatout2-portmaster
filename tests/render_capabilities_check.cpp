#include "../runtime/render/capabilities.h"
#include <cassert>
#include <initializer_list>

using namespace fo2render;

int main() {
    // All combinations of device, runtime restrictions and cooked variants.
    for (unsigned mask=0;mask<64;++mask) {
        DeviceCapabilities caps;
        caps.bc123=mask&1;
        caps.astcLdr4x4=mask&2;
        const bool disableBC=mask&4, cpu=mask&8, bcAsset=mask&16, astcAsset=mask&32;
        const auto policy=texturePolicy(caps,disableBC,cpu);
        for (auto block : {BlockFormat::BC1,BlockFormat::BC2,BlockFormat::BC3})
            assert(caps.supports(block)==caps.bc123);
        assert(caps.supports(BlockFormat::ASTC4x4)==caps.astcLdr4x4);
        const auto selected=policy.select(bcAsset,astcAsset);
        if (cpu) assert(selected==TexturePath::RGBA);
        else if (bcAsset && caps.bc123 && !disableBC) assert(selected==TexturePath::BC);
        else if (astcAsset && caps.astcLdr4x4) assert(selected==TexturePath::ASTC4x4);
        else assert(selected==TexturePath::RGBA);
    }
}
