#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace fo2guest {
// Both FlatOut 2 save calls request a BMP from an A8R8G8B8 staging surface.
struct BitmapRect { int32_t left,top,right,bottom; };

inline bool surfaceBitmap(const void* bgra,uint32_t width,uint32_t height,int32_t pitch,
                          const BitmapRect* crop,std::vector<uint8_t>& out) {
    if (!bgra || !width || !height || pitch<=0 || uint64_t(width)*4>uint32_t(pitch) ||
        height>INT32_MAX) return false;
    const auto r=crop ? *crop : BitmapRect{0,0,int32_t(width),int32_t(height)};
    if (r.left<0 || r.top<0 || r.right<=r.left || r.bottom<=r.top ||
        uint32_t(r.right)>width || uint32_t(r.bottom)>height) return false;
    const uint32_t w=r.right-r.left,h=r.bottom-r.top;
    const uint64_t size=uint64_t(w)*h*4;
    if (size>UINT32_MAX-54 || uint64_t(pitch)*height>SIZE_MAX) return false;
    out.assign(54+size,0);
    auto word=[&](unsigned at,uint32_t value) {
        for (unsigned i=0;i<4;i++) out[at+i]=uint8_t(value>>(8*i));
    };
    out[0]='B'; out[1]='M';
    word(2,uint32_t(out.size())); word(10,54); word(14,40);
    word(18,w); word(22,h); out[26]=1; out[28]=32; word(34,uint32_t(size));
    for (uint32_t y=0;y<h;++y) {
        const auto* row=static_cast<const uint8_t*>(bgra)+size_t(r.bottom-1-y)*pitch;
        std::memcpy(out.data()+54+size_t(y)*w*4,row+size_t(r.left)*4,w*4);
    }
    return true;
}
}
