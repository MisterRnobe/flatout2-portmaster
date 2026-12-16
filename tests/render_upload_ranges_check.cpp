#include "../runtime/render/upload_ranges.h"
#include "../runtime/render/resident_streams.h"
#include <cassert>
#include <vector>

int main() {
    struct Slice { size_t offset; };
    fo2render::UploadRanges<Slice> cache;
    unsigned copies=0;
    auto upload=[&]{ return Slice{256*++copies}; };
    auto stream=std::make_shared<int>();
    assert(cache.bind(stream,1,16,128,upload).offset==256);
    assert(cache.bind(stream,1,16,128,upload).offset==256);
    assert(cache.bind(stream,1,20,124,upload).offset==260);
    // Misaligned offsets, incomplete ranges and changed revisions need new storage.
    assert(cache.bind(stream,1,18,4,upload).offset==512);
    assert(cache.bind(stream,1,18,8,upload).offset==768);
    assert(cache.bind(stream,2,18,8,upload).offset==1024);
    cache.clear();
    assert(cache.bind(stream,2,18,8,upload).offset==1280);
    // Same address, different control block, including after retirement.
    int id=0;
    auto source=[&]{ return std::shared_ptr<int>(&id,[](int*){}); };
    auto a=source(),b=source();
    assert(cache.bind(a,0,0,64,upload).offset==1536);
    assert(cache.bind(b,0,0,64,upload).offset==1792);
    b.reset();
    assert(cache.bind(a,0,0,64,upload).offset==2048);
    assert(cache.bind(std::shared_ptr<int>{},0,0,64,upload).offset==2304);

    using Data=std::vector<uint8_t>;
    fo2render::ResidentStreams<std::shared_ptr<Data>> resident(32);
    Data bytes{1,2,3,4,5,6,7,8};
    auto bind=[&](auto owner,unsigned version,unsigned frame,size_t start,size_t size) {
        return resident.bind(owner,version,frame,bytes.size(),start,size,
            [&](size_t shift,size_t length) {
                assert(shift+length==bytes.size());
                return std::make_shared<Data>(bytes.begin()+shift,bytes.end());
            });
    };
    assert(!bind(a,1,1,0,4));
    assert(!bind(a,1,1,4,4));
    assert(!bind(a,1,1,0,8));
    auto previous=bind(a,1,2,0,4);
    assert(previous && *previous==bytes && bind(a,1,2,4,4)==previous);
    // Changed vertices at the same address invalidate the previous pose.
    bytes[0]=42;
    assert(!bind(a,2,3,0,8));
    auto changed=bind(a,2,4,0,8);
    assert((*changed)[0]==42 && (*previous)[0]==1);
    // Odd index starts get a separate shifted binding.
    assert(!bind(a,2,4,2,6));
    auto shifted=bind(a,2,5,6,2);
    assert(shifted && shifted->size()==6 && (*shifted)[4]==bytes[6]);
    assert(resident.residentBytes()==14);
    assert(!bind(a,0,6,0,8) && !bind(a,2,6,1,4));
    auto replacement=source();
    assert(!bind(replacement,2,6,0,8));
    assert(resident.residentBytes()==6);
    a.reset();
    resident.prune(6);
    assert(resident.residentBytes()==0);
    assert(bind(replacement,2,7,0,8));
    resident.prune(127);
    assert(!resident.residentBytes() && (*previous)[0]==1);
    fo2render::ResidentStreams<int> small(7);
    for (unsigned frame=0;frame<4;++frame)
        assert(!small.bind(stream,1,frame,8,0,8,[](size_t,size_t){assert(false);return 1;}));
    fo2render::ResidentStreams<int> retry;
    unsigned attempts=0;
    for (unsigned frame=0;frame<3;++frame) {
        auto buffer=retry.bind(stream,1,frame,8,0,8,[&](size_t,size_t){return ++attempts==1 ? 0 : 1;});
        assert(buffer==int(frame==2));
    }
}
