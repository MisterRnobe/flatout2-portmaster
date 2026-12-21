// Feed little-endian uint32 length + uncompressed W32 bytes per track.
#include "../runtime/content/apple_assets.h"
#include "../runtime/guest/track_bindings.h"
#include "../runtime/scene/shadow_gather.h"
#include <cassert>
#include <cstdio>

using namespace fo2content;
static unsigned draws=0,billboards=0,views=0;

static void compare(Pack& pack,const Bytes& data) {
    size_t pos=0;
    auto word=[&]() {
        assert(pos+4<=data.size());
        uint32_t v;
        std::memcpy(&v,data.data()+pos,4);
        pos+=4;
        return v;
    };
    auto string=[&]() { while (data.at(pos++)) {} };
    assert(word()==0x20001);
    word();
    auto materials=word();
    while (materials--) {
        assert(word()==0x4354414d);
        string();
        pos+=116;
        string(); string(); string();
    }
    const auto streams=word();
    assert(streams<=256);
    uint32_t guest[4096]{};
    auto read=[&](uint32_t addr,void* out,size_t size) {
        if (addr%4 || addr+size>sizeof guest) return false;
        std::memcpy(out,guest+addr/4,size);
        return true;
    };
    for (unsigned i=0;i<streams;++i) {
        auto kind=word();
        assert(!word());
        auto n=word(),stride=kind==2 ? 2 : word();
        if (kind==1) word();
        const auto size=size_t(n)*stride;
        assert(size && pos+size<=data.size());
        guest[16*i+7]=kind==2 ? i+1 : stride;
        guest[16*i+9]=i+1;
        fo2scene::resources.upload(i+1,kind==2,size,0,data.data()+pos,size,true,false);
        pos+=size;
    }
    auto count=word();
    assert(count && count<=65536);
    struct Row { uint32_t h[13]{}; };
    std::vector<Row> rows(count);
    for (auto& row:rows) {
        auto& h=row.h;
        auto flags=word();
        word(); // material binding is live
        auto nv=word();
        h[3]=word();
        h[6]=nv|(word()<<16);
        h[5]=word();
        h[7]=word();
        auto refs=word(),vb=word(),vo=word();
        if (flags) {
            assert(refs==1);
            ++billboards;
            continue;
        }
        auto ib=word(),io=word();
        assert(refs==2 && vb<streams && ib<streams);
        h[4]=guest[vb*16+7];
        h[8]=vo/h[4] | ((io/2)<<16);
        h[9]=(vb+1)*64;
        h[10]=(ib+1)*64;
    }
    auto fixed=word();
    for (unsigned i=0;i<fixed;++i) {
        assert(word()==i && word()==i);
        pos+=28;
    }
    auto mapped=[&](uint32_t addr,void* out,size_t size) {
        if (addr==40 && size==4) {
            std::memcpy(out,&rows.front().h[10],4);
            return true;
        }
        return addr>=64 && read(addr-64,out,size);
    };
    fo2guest::TrackBindings binding(&pack,mapped,0,count,fixed);
    assert(binding);
    struct Entry { unsigned id; fo2scene::Bounds box; fo2scene::Item item; };
    std::vector<Entry> entries;
    for (unsigned i=0;i<count;++i) {
        const auto& h=rows[i].h;
        if (!h[4]) continue;
        fo2scene::Item item{};
        assert(binding.bind(mapped,i,h,item));
        const auto box=fo2scene::bounds(item);
        assert(!std::memcmp(&item.staticBox,&box,sizeof box));
        ++draws;
        entries.push_back({i,box,std::move(item)});
    }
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
    for (unsigned i=0;i<streams;++i) fo2scene::resources.retire(i+1);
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
