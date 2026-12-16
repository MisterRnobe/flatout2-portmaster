#include "../runtime/render/upload_ranges.h"
#include <cassert>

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
}
