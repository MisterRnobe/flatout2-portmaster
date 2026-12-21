#pragma once
#include "asset_pack.h"

namespace fo2content {
// String offsets refer to the verified file view. Keep the four vectors
// and scalar bit patterns intact (including non-finite float values).
struct ModelMaterial {
    uint32_t begin,end;
    std::array<uint32_t,4> offsets,lengths;
    std::array<uint8_t,92> parameters;
};

inline std::vector<ModelMaterial> modelMaterials(Pack& pack,const Bytes& file,
                                                 uint32_t prefix,uint32_t count) {
    if (!count || count>1024 || prefix<8 || prefix>file.size()) return {};
    auto bytes=pack.read({ModelMaterials,count,prefix,0,pack.fingerprint(file.data(),prefix)},108*count);
    if (bytes.size()!=108*count) return {};
    uint32_t header[2];
    std::memcpy(header,file.data(),8);
    if (header[0]!=0x20000 || header[1]!=count) return {};
    std::vector<ModelMaterial> rows;
    rows.reserve(count);
    uint32_t pos=8;
    for (unsigned j=0;j<count;++j) {
        ModelMaterial row{};
        row.begin=pos;
        if (prefix-pos<4 || std::memcmp(file.data()+pos,"MATC",4)) return {};
        pos+=4;
        const auto* src=bytes.data()+108*j;
        std::memcpy(row.lengths.data(),src,16);
        std::memcpy(row.parameters.data(),src+16,92);
        for (unsigned slot=0;slot<4;++slot) {
            const auto length=row.lengths[slot];
            if (length>=prefix-pos || file[pos+length] || std::memchr(file.data()+pos,0,length)) return {};
            row.offsets[slot]=pos;
            pos+=length+1;
            if (!slot) {
                if (prefix-pos<116) return {};
                constexpr unsigned order[]={1,0,3,2,4,5};
                for (unsigned i=0;i<6;++i)
                    if (std::memcmp(src+16+4*i,file.data()+pos+4*order[i],4)) return {};
                if (std::memcmp(src+40,file.data()+pos+48,68)) return {};
                pos+=116;
            }
        }
        row.end=pos;
        rows.push_back(row);
    }
    if (pos!=prefix) return {};
    return rows;
}
}
