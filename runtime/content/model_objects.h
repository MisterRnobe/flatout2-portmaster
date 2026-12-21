#pragma once
#include "asset_pack.h"
#include <cmath>

namespace fo2content {
// Offsets point into the verified file view. Links are ordinals within the
// surface or group array, independent of the current instance's addresses.
struct ObjectRow {
    uint32_t begin,name,length,data,links,end;
    std::array<float,10> bounds{};
    std::vector<uint32_t> refs;
};
using ObjectTables=std::array<std::vector<ObjectRow>,3>;

inline ObjectTables modelObjects(Pack& pack,const Bytes& file,uint32_t start,uint32_t surfaces) {
    if (start>=file.size() || file.size()>(32u<<20)) return {};
    const uint32_t size=file.size()-start;
    auto index=pack.read({ModelObjects,surfaces,size,0,pack.fingerprint(file.data()+start,size)},
                         12+4096*(56+16+16));
    ObjectTables result;
    size_t cursor=0;
    uint32_t pos=start;
    auto word=[](const uint8_t* src) {
        uint32_t value;
        std::memcpy(&value,src,4);
        return value;
    };
    auto string=[&](uint32_t length) {
        if (length>=file.size()-pos || file[pos+length] || std::memchr(file.data()+pos,0,length)) return false;
        pos+=length+1;
        return true;
    };
    constexpr const char* tags[]={"BMOD","MESH","OBJC"};
    for (unsigned kind=0;kind<3;++kind) {
        if (index.size()-cursor<4 || file.size()-pos<4) return {};
        const auto count=word(index.data()+cursor);
        if (count>4096 || count!=word(file.data()+pos)) return {};
        cursor+=4;
        pos+=4;
        auto& table=result[kind];
        table.reserve(count);
        for (unsigned j=0;j<count;++j) {
            if (index.size()-cursor<16 || file.size()-pos<8) return {};
            const auto* src=index.data()+cursor;
            if (word(src)!=pos-start || std::memcmp(file.data()+pos,tags[kind],4)) return {};
            ObjectRow row{};
            row.begin=pos;
            pos+=kind ? 4 : 8;
            row.name=pos;
            row.length=word(src+4);
            const auto secondary=word(src+8),refs=word(src+12);
            cursor+=16;
            if (!string(row.length) || (kind ? !string(secondary) : secondary!=0)) return {};
            const uint32_t bytes=kind==0 ? 28 : kind==1 ? 72 : 68;
            if (file.size()-pos<bytes) return {};
            row.data=pos;
            pos+=bytes;
            if (!kind) {
                if (index.size()-cursor<40) return {};
                std::memcpy(row.bounds.data(),index.data()+cursor,40);
                cursor+=40;
                for (auto v:row.bounds) if (!std::isfinite(v)) return {};
            }
            if (kind!=2) {
                if (file.size()-pos<4 || refs!=word(file.data()+pos) ||
                    refs>(kind ? 3u : surfaces)) return {};
                pos+=4;
            } else if (refs) return {};
            row.links=pos;
            if (refs>(file.size()-pos)/4) return {};
            for (unsigned k=0;k<refs;++k,pos+=4) {
                auto id=word(file.data()+pos);
                if (id>=(kind ? result[0].size() : surfaces)) return {};
                row.refs.push_back(id);
            }
            row.end=pos;
            table.push_back(std::move(row));
        }
    }
    if (pos!=file.size() || cursor!=index.size()) return {};
    return result;
}
}
