#pragma once
#include "../render/image.h"
#include <array>
#include <mutex>
#include <unordered_map>
#include <zlib.h>

namespace fo2render::gles2 {
using SkyFaces = std::array<std::shared_ptr<Image>,5>;

// Only inspect uploads. Reading the archive from the renderer would bypass
// the game's track selection and the ordered texture lifetime.
class SkyTextures {
    static constexpr uint32_t groups[][5] = {
#include "sky_index.inc"
    };
    struct Face {
        std::weak_ptr<Image> owner;
        std::shared_ptr<Image> texture;
        uint64_t stamp;
    };
    std::mutex mutex;
    std::unordered_map<uint32_t,Face> faces;
    uint64_t sequence = 0;
public:
    void observe(const std::shared_ptr<Image>& src, const Bytes& blocks, const uint8_t* rgba) {
        const auto w=src->width, h=src->height;
        if (!rgba || src->faces!=1 || (w!=512 && w!=1024) ||
            (h!=w && h*2!=w) || blocks.size()!=size_t(w)*h/2) return;
        const uint32_t id=uint32_t(crc32(0,blocks.data(),unsigned(blocks.size())));
        bool known=false;
        for (const auto& group:groups) for (auto key:group) known |= key==id;
        if (!known) return;
        // Bound each complete sky to 768 KiB per side of the CPU/GPU upload.
        auto image=std::make_shared<Image>();
        const unsigned step=w/256;
        image->width=256;
        image->height=h/step;
        auto& dst=image->rgba.emplace_back(256*image->height*4);
        for (unsigned y=0;y<image->height;++y) for (unsigned x=0;x<256;++x) {
            unsigned sum[3]={};
            for (unsigned dy=0;dy<step;++dy) for (unsigned dx=0;dx<step;++dx) {
                const auto* pixel=rgba+4*((y*step+dy)*w+x*step+dx);
                for (unsigned c=0;c<3;++c) sum[c]+=pixel[c];
            }
            for (unsigned c=0;c<3;++c) dst[4*(y*256+x)+c]=sum[c]/(step*step);
            dst[4*(y*256+x)+3]=255;
        }
        std::lock_guard<std::mutex> lock(mutex);
        for (auto it=faces.begin();it!=faces.end();) {
            if (it->second.owner.expired() || it->second.owner.lock()==src) it=faces.erase(it);
            else ++it;
        }
        faces[id]={src,image,++sequence};
    }

    SkyFaces current() {
        std::lock_guard<std::mutex> lock(mutex);
        SkyFaces result{};
        uint64_t latest=0;
        for (const auto& group:groups) {
            uint64_t oldest=UINT64_MAX;
            SkyFaces next{};
            for (unsigned i=0;i<5;++i) {
                auto it=faces.find(group[i]);
                if (it==faces.end() || it->second.owner.expired()) break;
                next[i]=it->second.texture;
                oldest=std::min(oldest,it->second.stamp);
                if (i==4 && oldest>latest) { result=next; latest=oldest; }
            }
        }
        return result;
    }
};
inline SkyTextures skies;
}
