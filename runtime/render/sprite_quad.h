#pragma once
#include "commands.h"
#include <cstring>

namespace fo2render {
// Four independent positions, a shared BGRA and two opposite UV corners.
// Compare float bits so signed zeros and texture seams survive unchanged.
struct SpriteQuad {
    uint32_t positions[4][3],bgra,uv[2][2];
    static constexpr size_t inputBytes=96;
    static bool compatible(const uint8_t* src,size_t size) {
        if (!size || size%inputBytes) return false;
        for (size_t i=0;i<size;i+=inputBytes) {
            uint32_t v[4][6];
            std::memcpy(v,src+i,sizeof v);
            if (v[0][3]!=v[1][3] || v[0][3]!=v[2][3] || v[0][3]!=v[3][3] ||
                v[0][4]!=v[3][4] || v[1][4]!=v[2][4] ||
                v[0][5]!=v[1][5] || v[2][5]!=v[3][5]) return false;
        }
        return true;
    }
    static void pack(uint8_t* dst,const uint8_t* src,size_t size) {
        for (size_t i=0;i<size;i+=inputBytes) {
            SpriteQuad q;
            for (unsigned j=0;j<4;++j) std::memcpy(q.positions[j],src+i+24*j,12);
            std::memcpy(&q.bgra,src+i+12,4);
            std::memcpy(q.uv[0],src+i+16,8);
            std::memcpy(q.uv[1],src+i+64,8);
            std::memcpy(dst,&q,sizeof q);
            dst+=sizeof q;
        }
    }
};
static_assert(sizeof(SpriteQuad)==68);

inline bool spriteQuadRange(const Draw& d,size_t end,size_t& start) {
    if (d.origin!=Draw::Origin::Scene || d.streamKind!=Draw::StreamKind::Sprites ||
        !d.vs || !d.vs->quadVariant || !d.indices || d.baseVertex<0 || d.perInstanceMask ||
        d.primitive!=Primitive::Triangles || d.strides[0]!=24 || !d.streams[0] ||
        !d.streams[0]->streamed || d.attributes.size()!=3) return false;
    const auto& a=d.attributes;
    if (a[0].stream || a[1].stream || a[2].stream ||
        a[0].slot!=0 || a[0].offset!=0 || a[0].type!=Element::Float3 ||
        a[1].slot!=2 || a[1].offset!=12 || a[1].type!=Element::Color ||
        a[2].slot!=3 || a[2].offset!=16 || a[2].type!=Element::Float2) return false;
    const uint64_t first=uint64_t(d.offsets[0])+uint64_t(d.baseVertex)*24;
    if (first>=end || end>d.streams[0]->bytes.size() || end-first<4096) return false;
    start=size_t(first);
    return (end-start)%SpriteQuad::inputBytes==0;
}
}
