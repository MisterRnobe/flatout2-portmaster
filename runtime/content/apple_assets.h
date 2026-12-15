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
class AppleSHA256 {
    CC_SHA256_CTX context{};
public:
    AppleSHA256() { CC_SHA256_Init(&context); }
    void update(const void* ptr,size_t size) {
        CC_SHA256_Update(&context,ptr,static_cast<CC_LONG>(size));
    }
    Digest finish() {
        Digest digest{};
        CC_SHA256_Final(digest.data(),&context);
        return digest;
    }
};
inline Pack& assets() {
    static Pack pack(std::getenv("FO2_CONTENT_PACK"),sha);
    return pack;
}
inline bool verify() {
    static const bool enabled=std::getenv("FO2_VERIFY_CONTENT")!=nullptr;
    return enabled;
}
}
