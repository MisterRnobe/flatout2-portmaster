#include "../runtime/content/apple_assets.h"
#include "../runtime/content/texture_path.h"
#include "../runtime/guest/dxt_decode.h"
#include <cassert>
#include <cstdio>

int main(int argc,char** argv) {
    using namespace fo2content;
    assert(argc>=3);
    Pack pack(argv[1],sha);
    assert(!pack.empty());
    assert(!readTexturePath(pack,"") && !readTexturePath(pack,"not/a/real/texture.dds"));
    if (std::string(argv[2])=="--missing") {
        assert(argc==4 && !readTexturePath(pack,argv[3]));
        return 0;
    }
    unsigned levels=0;
    for (int i=2;i<argc;++i) {
        auto chain=readTexturePath(pack,argv[i]);
        assert(chain);
        auto w=chain->width,h=chain->height;
        for (const auto& level:chain->levels) {
            assert(level.pixels==decodeDXT(chain->mode,w,h,level.blocks.data(),level.blocks.size()));
            assert(level.pixels==pack.texture(chain->mode,w,h,level.blocks.data(),level.blocks.size()));
            w=std::max(1u,w/2);
            h=std::max(1u,h/2);
            ++levels;
        }
    }
    std::printf("Verified %d texture paths and %u levels\n",argc-2,levels);
}
