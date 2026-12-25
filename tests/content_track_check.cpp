// Feed little-endian uint32 length + uncompressed W32 bytes per track.
#include "track_fixture.h"
using namespace fo2content;
using track_fixture::Entry;
static unsigned draws=0,billboards=0,views=0;

static void compare(Pack& pack,const Bytes& data) {
    track_fixture::load(pack,data,draws,billboards,
        [](auto& entries,unsigned count,unsigned,auto& binding) {
        if (entries.size()>8) {
            using namespace fo2scene;
            ShadowTree reference,restored;
            reference.build(entries);
            float ground=0;
            assert(restored.restore(entries,count,binding.spatial(),[](const Entry& e){return e.id;},ground,true));
            std::vector<float> heights;
            for (auto& e:entries) heights.push_back(e.box.lo[1]);
            std::sort(heights.begin(),heights.end());
            assert(ground==heights[heights.size()/4]);
            for (unsigned j=0;j<16;++j) {
                Matrix camera=identity;
                auto& box=entries[j*entries.size()/16].box;
                for (unsigned a=0;a<3;++a) camera[12+a]=(box.lo[a]+box.hi[a])*0.5f;
                Lighting sun{{0.6f,0.8f,0}};
                std::array<Matrix,2> projections{sunProjection(camera,sun),sunProjection(camera,sun,farShadowSpan)};
                auto visible=[&](const ShadowTree& tree) {
                    GatherStats stats;
                    std::vector<std::pair<unsigned,unsigned>> hits;
                    tree.visit(entries,projections,true,stats,[&](const Entry& e,unsigned mask) {
                        hits.emplace_back(e.id,mask);
                    });
                    return hits;
                };
                assert(visible(reference)==visible(restored));
                ++views;
            }
        }
    });
}

int main(int argc,char** argv) {
    assert(argc==2);
    Pack pack(argv[1],sha);
    unsigned count=0;
    uint32_t size;
    while (std::fread(&size,4,1,stdin)) {
        assert(size && size<=32u<<20);
        Bytes data(size);
        assert(std::fread(data.data(),1,size,stdin)==size);
        compare(pack,data);
        ++count;
    }
    assert(count && std::feof(stdin));
    std::printf("Compared %u tracks, %u indexed draws, skipped %u billboard rows, %u shadow views\n",count,draws,billboards,views);
}
