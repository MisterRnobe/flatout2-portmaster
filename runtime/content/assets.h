#pragma once
#include "asset_pack.h"

// A target can provide fo2content::AssetSHA256 with update and finish.
#if defined(FO2_DIGEST_PROVIDER)
#include FO2_DIGEST_PROVIDER
#define FO2_PACKED_ASSETS 1
#elif defined(__APPLE__)
#include "../platform/apple_digest.h"
#define FO2_PACKED_ASSETS 1
#endif

#ifdef FO2_PACKED_ASSETS
namespace fo2content {
inline Digest sha(const void* ptr,size_t size) {
    AssetSHA256 digest;
    digest.update(ptr,size);
    return digest.finish();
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
#endif
