#pragma once
#include "live.h"
#include "../content/asset_pack.h"

namespace fo2scene {
// Only a complete, immutable upload proves a FAC1 stream identity.
// The queue can borrow this exact revision until its frame fence.
inline Snapshot uploadModel(Resources& registry,fo2content::Pack* pack,bool verify,
                            uint32_t handle,bool index,uint32_t size,uint32_t offset,
                            const void* src,uint32_t length,bool discard,bool dynamic) {
    const auto* key=pack && !dynamic && !offset && length==size
        ? pack->identify(index,src,size) : nullptr;
    if (key && verify) {
        auto prepared=pack->read(*key,size);
        if (prepared.size()!=size || std::memcmp(prepared.data(),src,size)) key=nullptr;
    }
    auto resource=registry.upload(handle,index,size,offset,src,length,discard,dynamic,
                                  key ? &std::get<4>(*key) : nullptr);
    return key ? resource : nullptr;
}
}
