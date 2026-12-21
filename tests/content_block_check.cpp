#include "../runtime/content/apple_assets.h"
#include "../runtime/content/block_path.h"
#include <cassert>
#include <cstdio>

int main(int argc,char** argv) {
    using namespace fo2content;
    assert(argc>=4);
    Pack pack(argv[1],sha);
    if (std::string(argv[3])=="--astc") {
        assert(argc==5);
        auto chain=readBlockPath(pack,argv[4],argv[2],true);
        assert(chain && chain->astc.size()==chain->levels.size());
        for (size_t i=0;i<chain->levels.size();++i) {
            const auto& level=chain->levels[i];
            assert(chain->astc[i].size()==level.blocks.size()*(chain->mode==1 ? 2 : 1));
        }
        return 0;
    }
    if (std::string(argv[3])=="--no-astc") {
        assert(argc==5 && !readBlockPath(pack,argv[4],argv[2],true));
        assert(readBlockPath(pack,argv[4],argv[2]));
        return 0;
    }
    if (std::string(argv[3])=="--missing") {
        assert(argc==5 && !readBlockPath(pack,argv[4],argv[2]));
        return 0;
    }
    if (std::string(argv[3])=="--replace") {
        assert(argc==5 && readBlockPath(pack,argv[4],argv[2]));
        assert(readBlockPath(pack,argv[4],argv[2]));
        const auto path=std::string(argv[2])+"/data.bfs";
        assert(std::rename((path+".new").c_str(),path.c_str())==0);
        assert(!readBlockPath(pack,argv[4],argv[2]));
        return 0;
    }
    unsigned levels=0;
    size_t bytes=0;
    for (int i=3;i<argc;++i) {
        auto chain=readBlockPath(pack,argv[i],argv[2]);
        assert(chain);
        auto w=chain->width,h=chain->height;
        for (const auto& level:chain->levels) {
            assert(level.pixels.empty());
            assert(level.blocks.size()==((w+3)/4)*((h+3)/4)*(chain->mode==1 ? 8 : 16));
            bytes+=level.blocks.size();
            w=std::max(1u,w/2);
            h=std::max(1u,h/2);
            ++levels;
        }
    }
    std::printf("Verified %d BC paths, %u levels and %zu bytes\n",argc-3,levels,bytes);
}
