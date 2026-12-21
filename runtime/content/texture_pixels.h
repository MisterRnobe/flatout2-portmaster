#pragma once
#include <cstdio>
#include <cstdlib>
#include "../render/dxt_decode.h"
#include "assets.h"

inline std::vector<uint8_t> texturePixels(unsigned mode,uint32_t w,uint32_t h,
                                          const uint8_t* raw,size_t bytes) {
#if defined(FO2_PACKED_ASSETS)
    using namespace fo2content;
    auto pixels=assets().texture(mode,w,h,raw,bytes);
    if (!pixels.empty()) {
        if (verify() && pixels!=decodeDXT(mode,w,h,raw,bytes))
            throw std::runtime_error("Cooked texture mismatch");
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 CONTENT] rgba %ux%u mode=%u\n",w,h,mode);
        return pixels;
    }
#endif
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 DXT DECODE] width=%u height=%u mode=%u bytes=%zu\n",w,h,mode,bytes);
    return decodeDXT(mode,w,h,raw,bytes);
}
