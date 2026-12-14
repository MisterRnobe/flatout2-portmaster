#pragma once
#include "asset_pack.h"
#include <CommonCrypto/CommonDigest.h>
#include <cstdio>

namespace fo2content {
inline Digest sha(const void* ptr,size_t size) {
    Digest digest{};
    CC_SHA256(ptr,static_cast<CC_LONG>(size),digest.data());
    return digest;
}
inline Pack& assets() {
    static Pack pack(std::getenv("FO2_CONTENT_PACK"),sha);
    return pack;
}
inline bool verify() {
    static const bool enabled=std::getenv("FO2_VERIFY_CONTENT")!=nullptr;
    return enabled;
}
}
