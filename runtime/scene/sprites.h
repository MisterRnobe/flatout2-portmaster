#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fo2scene {
// Both programs read XYZ, packed diffuse and UV. Static2x brightens RGB
// before fog and blending. Alpha is never doubled, including soft edges.
enum class Sprite { None, Static2x, Tinted2x, Modulate };

inline Sprite validateSprite(Sprite candidate,const float* clip,unsigned stride,bool depth,bool write,
                             bool blend,bool alphaTest,bool dynamic,bool target) {
    if (stride!=24 || !depth || target || !clip) return Sprite::None;
    for (unsigned i=0;i<16;++i) if (!std::isfinite(clip[i])) return Sprite::None;
    // HUD and fullscreen overlays share the bytecode and can have depth enabled.
    if (std::abs(clip[12])+std::abs(clip[13])+std::abs(clip[14])<1e-6f)
        return Sprite::None;
    if ((candidate==Sprite::Static2x || candidate==Sprite::Tinted2x) && write!=blend && (alphaTest || write))
        return candidate;
    if (candidate==Sprite::Modulate && ((dynamic && blend) || (!write && (!alphaTest || blend))))
        return candidate;
    return Sprite::None;
}

inline Sprite spriteProgram(uint64_t vs,size_t vsBytes,uint64_t ps,size_t psBytes,
                            const float* clip,unsigned stride,bool depth,bool write,
                            bool blend,bool alphaTest,bool dynamic,bool target) {
    const bool tinted=vs==0x119ca7f6d682b2aaull && vsBytes==88;
    if (!tinted && (vs!=0xe539ac0c9672e9baull || vsBytes!=84))
        return Sprite::None;
    Sprite candidate=Sprite::None;
    if (ps==0x1b4eadc83a994796ull && psBytes==48)
        candidate=tinted ? Sprite::Tinted2x : Sprite::Static2x;
    if (!tinted && ps==0x12ac2783e5b09938ull && psBytes==32) candidate=Sprite::Modulate;
    return validateSprite(candidate,clip,stride,depth,write,blend,alphaTest,dynamic,target);
}
}
