#pragma once
#include "asset_pack.h"
#include <optional>
#include <string>

namespace fo2content {
struct ModelLink {
    uint32_t raw,packed;
    Digest stored;
};
inline std::optional<ModelLink> findModelPath(Pack& pack,std::string path) {
    if (path.empty() || path.size()>1023 || path.find('\0')!=std::string::npos) return {};
    for (char& ch:path) {
        if (ch=='\\') ch='/';
        else if (ch>='A' && ch<='Z') ch+='a'-'A';
    }
    const auto id=pack.fingerprint(path.data(),path.size());
    const auto link=pack.read({ModelPath,0,0,0,id},40+1023);
    if (link.size()!=40+path.size() || std::memcmp(link.data()+40,path.data(),path.size())) return {};
    uint32_t raw,packed;
    Digest stored;
    std::memcpy(&raw,link.data(),4);
    std::memcpy(&packed,link.data()+4,4);
    std::memcpy(stored.data(),link.data()+8,32);
    if (!raw || !packed || raw>(32u<<20) || packed>(32u<<20)) return {};
    return ModelLink{raw,packed,stored};
}
}
