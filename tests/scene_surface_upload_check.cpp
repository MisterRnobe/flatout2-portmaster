#include "../runtime/guest/surface_upload.h"
#include <cassert>

int main() {
    using fo2guest::packedSurface;
    const uint8_t src[]={1,2,3,4,5,6,7,8,90,91,92,93,9,10,11,12,13,14,15,16};
    std::vector<uint8_t> out;
    for (uint32_t format:{21u,22u}) {
        assert(packedSurface({2,2,format},format,src,sizeof src,12,out));
        assert(out.size()==16 && !std::memcmp(src,out.data(),8) && !std::memcmp(src+12,out.data()+8,8));
    }
    assert(packedSurface({2,2,28},21,src,sizeof src,12,out));
    assert((out==std::vector<uint8_t>{4,8,12,16}));
    assert(!packedSurface({2,2,32},22,src,sizeof src,12,out));
    assert(!packedSurface({2,2,21},21,src,sizeof src-1,12,out));
    assert(!packedSurface({2,2,21},21,src,sizeof src,7,out));
    assert(!packedSurface({UINT32_MAX,2,21},21,src,sizeof src,12,out));
    assert(!packedSurface({2,UINT32_MAX,21},21,src,sizeof src,12,out));
    assert(!packedSurface({2,0,21},21,src,sizeof src,12,out));
    assert(!packedSurface({2,2,21},21,nullptr,sizeof src,12,out));
}
