#include "../runtime/guest/surface_blocks.h"
#include <cassert>

int main() {
    using namespace fo2guest::blocks;
    std::vector<uint8_t> in(8*8*4),out;
    for (unsigned i=0;i<64;++i) {
        in[i*4+(i%8<4 ? 2 : 0)]=255; // red left, blue right
        in[i*4+3]=uint8_t(i);
    }
    assert(convert(in.data(),in.size(),8,8,false,bc1,out) && out.size()==32);
    auto rgba=decodeDXT(1,8,8,out.data(),out.size());
    for (unsigned i=0;i<64;++i) {
        assert(rgba[4*i]==(i%8<4 ? 255 : 0));
        assert(rgba[4*i+2]==(i%8<4 ? 0 : 255));
        assert(rgba[4*i+3]==255);
    }
    assert(!convert(in.data(),in.size()-1,8,8,false,bc1,out));
    assert(!convert(in.data(),in.size(),8,4,false,bc1,out));
    assert(!convert(in.data(),in.size(),8,8,false,0,out));
    assert(!convert(nullptr,64,8,4,true,bc3,out));
    assert(!convert(in.data(),63,8,4,true,bc3,out));
    assert(!convert(in.data(),256,8,0,true,bc3,out));
    assert(!convert(in.data(),256,8,6,true,bc3,out));
    for (unsigned width:{16u,20u,28u,60u,64u}) {
        in.resize(width*width);
        Pixel block[16];
        for (unsigned i=0;i<width*width/16;++i) {
            for (auto& pixel:block) pixel={0,255,0,uint8_t(i<width*width/32 ? 255 : 0)};
            encode(block,true,in.data()+16*i);
        }
        assert(convert(in.data(),in.size(),width,16,true,bc3,out));
        assert(out.size()==256);
        rgba=decodeDXT(5,16,16,out.data(),out.size());
        for (unsigned i=0;i<256;++i) {
            assert(!rgba[4*i] && rgba[4*i+1]==255 && !rgba[4*i+2]);
            if (i<32) assert(rgba[4*i+3]==255);
            if (i>=224) assert(!rgba[4*i+3]);
        }
    }
    for (unsigned width:{7936u,2944u,6656u,5376u,8192u})
        for (unsigned i=0;i<2048;++i) {
            auto k=triangle(i,width,2048);
            float sum=0;
            assert(k.count && k.count<=8 && k.first+k.count<=width);
            for (auto w:k.weights) sum+=w;
            assert(std::abs(sum-1.f)<1e-5f);
        }
}
