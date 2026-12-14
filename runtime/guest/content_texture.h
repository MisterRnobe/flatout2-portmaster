#pragma once
#include "dxt_decode.h"
#if defined(__APPLE__) && !defined(FO2_IOS)
#include "../content/apple_assets.h"
#endif

inline std::vector<uint8_t> texturePixels(unsigned mode,uint32_t w,uint32_t h,
                                          const uint8_t* raw,size_t bytes) {
#if defined(__APPLE__) && !defined(FO2_IOS)
    using namespace fo2content;
    const auto side=w>h?w:h;
    if ((side==64 || side==128) && !assets().empty() && raw && bytes<=65536) {
        auto pixels=assets().read({RGBA,mode,w,h,sha(raw,bytes)},size_t(w)*h*4);
        if (!pixels.empty() && pixels.size()==size_t(w)*h*4) {
            if (verify() && pixels!=decodeDXT(mode,w,h,raw,bytes))
                throw std::runtime_error("Cooked texture mismatch");
            if (std::getenv("FO2_CONTENT_TRACE"))
                std::fprintf(stderr,"[FO2 CONTENT] rgba %ux%u mode=%u\n",w,h,mode);
            return pixels;
        }
    }
#endif
    return decodeDXT(mode,w,h,raw,bytes);
}
