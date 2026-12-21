#include "../runtime/guest/surface_bitmap.h"
#include <cassert>

int main() {
    using namespace fo2guest;
    const uint32_t src[]={0x00112233,0x44445566,0xffffffff,0xaa778899,0xccabcdef,0xffffffff};
    std::vector<uint8_t> bmp;
    assert(surfaceBitmap(src,2,2,12,nullptr,bmp));
    assert(bmp.size()==70 && bmp[0]=='B' && bmp[1]=='M' && bmp[2]==70 && bmp[10]==54);
    assert(bmp[18]==2 && bmp[22]==2 && bmp[26]==1 && bmp[28]==32 && bmp[34]==16);
    assert(!std::memcmp(bmp.data()+54,src+3,8) && !std::memcmp(bmp.data()+62,src,8));
    BitmapRect crop{1,0,2,1};
    assert(surfaceBitmap(src,2,2,12,&crop,bmp));
    assert(bmp.size()==58 && bmp[18]==1 && bmp[22]==1 && bmp[54]==0x66 && bmp[57]==0x44);
    for (auto r:{BitmapRect{-1,0,1,1},BitmapRect{1,1,1,1},BitmapRect{1,0,3,1},BitmapRect{0,0,2,3}})
        assert(!surfaceBitmap(src,2,2,12,&r,bmp));
    assert(!surfaceBitmap(src,2,2,7,nullptr,bmp));
    assert(!surfaceBitmap(src,2,2,-1,nullptr,bmp));
    assert(!surfaceBitmap(src,2,INT32_MAX,12,nullptr,bmp));
}
