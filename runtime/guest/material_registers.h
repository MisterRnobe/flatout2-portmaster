#pragma once
#include <array>
#include <cstdint>
#include <cstring>

namespace fo2guest {
// 5B1170 refreshes two independent groups, then submits the entire VS
// range. VS16 and VS20 are supplied elsewhere and must survive the update.
struct MaterialRegisters {
    static constexpr uint32_t vertexAddress=0x8e5870, pixelAddress=0x8e5d90;
    std::array<float,28> vertex;
    std::array<float,4> pixel;
    bool lighting=false,tint=false,sendPixel=false;
    uint32_t cx=0;

    template<class Read>
    bool prepare(uint32_t key,uint32_t previous,bool force,Read read,bool verify) {
        const auto lightByte=(key>>16)&255u, tintByte=key>>24;
        lighting=force || lightByte!=((previous>>16)&255u);
        tint=force || tintByte!=(previous>>24);
        sendPixel=false;
        cx=lightByte;
        float unit;
        // The game also writes VS16 and VS20 independently. Capture the
        // complete range before replacing the dirty lighting/tint groups.
        if (!read(vertexAddress,vertex.data(),sizeof vertex) ||
            (verify && !read(pixelAddress,pixel.data(),sizeof pixel))) return false;
        if ((lighting || tint) && !read(0x67db7c,&unit,4)) return false;
        if (lighting) {
            float source[12],bias[3];
            if (!read(0x8e5730,source,48) || !read(0x8e56f0,bias,12)) return false;
            const double scale=double(lightByte)*unit;
            for (unsigned i=0;i<12;++i) {
                double v=source[i]*scale;
                // The lift keeps the first W in x87 and reloads the other
                // two from float storage before adding the bias.
                if (i%4==3) v=(i==3 ? v : double(float(v)))+bias[i/4];
                vertex[4+i]=float(v);
            }
        }
        if (tint) {
            float source[8];
            uint32_t enabled;
            if (!read(0x8e5700,source,32) || !read(0x8e5df0,&enabled,4)) return false;
            const float scale=float(double(tintByte)*unit);
            for (unsigned i=0;i<8;++i) vertex[20+i]=float(double(source[i])*scale);
            std::memcpy(pixel.data(),vertex.data()+20,16);
            std::memcpy(&cx,source+3,4);
            sendPixel=enabled!=0;
        }
        return true;
    }
};
}
