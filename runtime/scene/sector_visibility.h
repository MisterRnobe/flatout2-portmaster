#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fo2scene {
// A camera position is classified against a compact binary partition.
// An internal node's low 15 bits are relative to the next node.
struct SectorVisibility {
    using Point=std::array<float,3>;
    struct Node { uint16_t code; int16_t normal[3]; float offset; };
    static constexpr uint32_t outside=0x7fff;
    uint32_t sector=outside;
    std::vector<uint8_t> groups,mask;

    template<class Fetch>
    bool locate(const Point& point,const Point& lo,const Point& hi,Fetch fetch) {
        sector=outside;
        for (unsigned i=0;i<3;++i) {
            if (!std::isfinite(point[i])) return false;
            if (point[i]<lo[i] || point[i]>hi[i]) return true;
        }
        uint32_t index=0;
        for (unsigned depth=0;depth<1024;++depth) {
            Node n;
            if (!fetch(index,n)) return false;
            if (n.code&0x8000) {
                sector=n.code&outside;
                return true;
            }
            constexpr double unit=1.f/32767;
            auto term=[&](unsigned i){return n.normal[i]*unit*point[i];};
            double distance=((term(2)+term(0))+term(1))+n.offset;
            if (!std::isfinite(distance)) return false;
            index+=n.code+(distance>0 ? 2 : 1);
        }
        return false;
    }

    // Prefix codes run least-significant bit first. Zero advances to the
    // next entry, one jumps to an absolute index. Leaves encode a byte.
    template<class Symbol,class Byte>
    bool unpack(uint32_t count,uint32_t bit,Symbol symbol,Byte byte) {
        if (count>16384) return false;
        groups.resize((count+7)/8);
        uint16_t root;
        if (!symbol(0,root)) return false;
        for (auto& output:groups) {
            uint32_t index=0;
            uint16_t code=root;
            for (unsigned depth=0;!(code&0x8000);++depth) {
                uint8_t input;
                if (depth>=255 || bit==UINT32_MAX || !byte(bit/8,input)) return false;
                index=((input>>(bit%8))&1) ? code : index+1;
                ++bit;
                if (!symbol(index,code)) return false;
            }
            output=uint8_t(code);
        }
        return true;
    }
    bool expand(const std::vector<int16_t>& mapping) {
        if (mapping.size()>mask.size()*8) return false;
        for (size_t i=0;i<mapping.size();++i) {
            int group=mapping[i];
            if (group<0) continue;
            if (size_t(group/8)>=groups.size()) return false;
            if (groups[group/8]&(1u<<(group%8))) mask[i/8]|=uint8_t(1u<<(i%8));
        }
        return true;
    }
};
}
