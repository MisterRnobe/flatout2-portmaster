#pragma once
#include "asset_pack.h"
#include <algorithm>
#include <optional>
#include <string>

namespace fo2content {
struct TextureLevel { Bytes blocks,pixels; };
struct TextureChain {
    uint32_t mode,width,height;
    std::vector<TextureLevel> levels;
    bool fontAtlas=false;
    std::vector<Bytes> astc{}; // GPU-only variant. levels keeps the original DXT.
};

inline bool normalizeTexturePath(std::string& path) {
    if (path.empty() || path.size()>1023 || path.find('\0')!=std::string::npos) return {};
    for (char& ch:path) {
        if (ch=='\\') ch='/';
        else if (ch>='A' && ch<='Z') ch+='a'-'A';
    }
    return true;
}

// FAT1 is one 2048-square BC3 level in the same layout as the resize cache.
inline std::optional<TextureChain> readFontAtlas(Pack& pack,std::string path) {
    if (!normalizeTexturePath(path) || path.compare(0,18,"data/global/fonts/")!=0) return {};
    const auto id=pack.fingerprint(path.data(),path.size());
    const size_t size=8+path.size()+2048*2048;
    auto data=pack.read({FontAtlas,0,0,0,id},size);
    if (data.size()!=size || std::memcmp(data.data(),"FAT1",4)) return {};
    uint32_t length;
    std::memcpy(&length,data.data()+4,sizeof length);
    if (length!=path.size() || std::memcmp(data.data()+8,path.data(),length)) return {};
    data.erase(data.begin(),data.begin()+8+length);
    TextureChain result{5,2048,2048,{}};
    result.fontAtlas=true;
    result.levels.push_back({std::move(data),{}});
    return result;
}

inline std::optional<TextureChain> readTexturePath(Pack& pack,std::string path) {
    if (!normalizeTexturePath(path)) return {};
    const auto id=pack.fingerprint(path.data(),path.size());
    const auto data=pack.read({TexturePath,0,0,0,id},6u<<20);
    if (data.size()<24+path.size() || std::memcmp(data.data(),"FTX1",4)) return {};
    uint32_t header[5];
    std::memcpy(header,data.data()+4,sizeof header);
    auto [mode,w,h,count,length]=header;
    if (length!=path.size() || std::memcmp(data.data()+24,path.data(),length) ||
        (mode!=1 && mode!=3 && mode!=5) || !w || !h || w>2048 || h>2048 ||
        (w&(w-1)) || (h&(h-1))) return {};
    unsigned full=1;
    for (auto side=std::max(w,h);side>1;side>>=1) ++full;
    if (count!=1 && count!=full) return {};
    TextureChain result{mode,w,h,{}};
    size_t pos=24+length;
    for (unsigned i=0;i<count;++i) {
        const size_t n=((w+3)/4)*((h+3)/4)*(mode==1 ? 8 : 16);
        Digest source;
        if (data.size()-pos<source.size()+n) return {};
        std::memcpy(source.data(),data.data()+pos,source.size());
        pos+=source.size();
        auto pixels=pack.read({RGBA,mode,w,h,source},w*h*4);
        if (pixels.size()!=w*h*4) return {};
        result.levels.push_back({Bytes(data.begin()+pos,data.begin()+pos+n),std::move(pixels)});
        pos+=n;
        w=std::max(1u,w/2);
        h=std::max(1u,h/2);
    }
    if (pos!=data.size()) return {};
    return result;
}
}
