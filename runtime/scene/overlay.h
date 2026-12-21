#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fo2scene {
enum class Overlay { None, Modulate, Color, Masked, Flare, Visibility, AlphaVisibility, Filter,
    PostLuma, PostRemap, PostCopy, PostThreshold, PostBox, PostCombine, PostMask, PostHighpass };

inline Overlay validateOverlay(Overlay kind,unsigned stride,const float* w,bool smallTarget) {
    using O=Overlay;
    if (smallTarget) {
        if (kind==O::Visibility && (stride==24 || stride==28 || stride==32 || stride==36 || stride==40)) return kind;
        if (kind==O::AlphaVisibility && (stride==24 || stride==32)) return kind;
        if (kind==O::Filter && stride==24) return kind;
        return O::None;
    }
    if (!w || !(std::abs(w[0])+std::abs(w[1])+std::abs(w[2])<1e-6f && std::abs(w[3]-1)<1e-6f))
        return O::None;
    if (stride==24 && (kind==O::Modulate || kind==O::Color || kind==O::Flare)) return kind;
    if (stride==28 && kind==O::Masked) return kind;
    return O::None;
}

// Original program IDs. The same modulate pair also draws perspective geometry.
inline Overlay overlayProgram(uint64_t vs,size_t nv,uint64_t ps,size_t np,unsigned stride,
                              const float* w,bool smallTarget) {
    if (smallTarget) {
        if (ps==0x2840df38f6960ecaull && np==20 &&
            ((vs==0x89c0c132d0ba3e6full && nv==60 && (stride==24 || stride==36)) ||
             (vs==0xbf5b70c8aecfe9afull && nv==60 && stride==28) ||
             (vs==0x3257ea8364e9f8c9ull && nv==60 && stride==32) ||
             (vs==0x55dd272696b96819ull && nv==72 && stride==40))) return Overlay::Visibility;
        if (nv==72 && np==40 &&
            ((stride==24 && vs==0x5b4db692a310dc3aull && ps==0xdccf8b9407c8dfaaull) ||
             (stride==32 && vs==0xa4b3bce3a7b185d4ull && ps==0x9bb09bbd0262298dull)))
            return Overlay::AlphaVisibility;
        if (vs==0xf568c1c5e006026bull && nv==56 && ps==0x9ad06a3ba9dc196bull && np==32 && stride==24)
            return Overlay::Filter;
        return Overlay::None;
    }
    if (!w || !(std::abs(w[0])+std::abs(w[1])+std::abs(w[2])<1e-6f && std::abs(w[3]-1)<1e-6f))
        return Overlay::None;
    if (stride==24) {
        if (vs==0xe539ac0c9672e9baull && nv==84 && ps==0x12ac2783e5b09938ull && np==32)
            return Overlay::Modulate;
        if (vs==0x488d873fd27d9afdull && nv==60 && ps==0x3db0c8705d775f5dull && np==20)
            return Overlay::Color;
        if (vs==0xa98a38246889657eull && nv==96 && ps==0x7e93d926fe2421f8ull && np==56)
            return Overlay::Flare;
    }
    if (stride==28 && vs==0x4743c644fa6274c5ull && nv==84 && ps==0x91e5412692f751b8ull && np==52)
        return Overlay::Masked;
    return Overlay::None;
}
}
