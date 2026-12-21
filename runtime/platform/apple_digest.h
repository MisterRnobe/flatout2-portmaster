#pragma once
#include "../content/asset_pack.h"
#include <CommonCrypto/CommonDigest.h>

namespace fo2content {
class AssetSHA256 {
    CC_SHA256_CTX context{};
public:
    AssetSHA256() { CC_SHA256_Init(&context); }
    void update(const void* ptr,size_t size) {
        auto bytes=static_cast<const uint8_t*>(ptr);
        while (size) {
            auto n=static_cast<CC_LONG>(size>UINT32_MAX ? UINT32_MAX : size);
            CC_SHA256_Update(&context,bytes,n);
            bytes+=n;
            size-=n;
        }
    }
    Digest finish() {
        Digest digest{};
        CC_SHA256_Final(digest.data(),&context);
        return digest;
    }
};
}
