#pragma once
#include <cstddef>
#include <cstdint>

namespace fo2scene {
enum class LitMaterial { None, Texture, Window, Diffuse, Specular, Lamp, Driver, Scaled, Sheared, Directional };

inline LitMaterial validateLighting(LitMaterial kind,bool write,bool blend,bool test) {
    using K=LitMaterial;
    switch (kind) {
        case K::Texture: return write!=blend && (write || test) ? kind : K::None;
        case K::Window: return write && blend && test ? kind : K::None;
        case K::Driver: return !test && (write!=blend) ? kind : K::None;
        case K::Lamp:
        case K::Directional: return !write && blend && !test ? kind : K::None;
        case K::Scaled: return !write && blend ? kind : K::None;
        case K::Sheared: return blend && (test || !write) ? kind : K::None;
        case K::Diffuse: return (test ? write!=blend : blend) ? kind : K::None;
        case K::Specular: return (test ? write!=blend : !write && blend) ? kind : K::None;
        default: return K::None;
    }
}

inline bool diffuseProgram(uint64_t vs,size_t vsBytes,uint64_t ps,size_t psBytes) {
    return vs==0xa345e42ad3d8a7a9ull && vsBytes==232 && ps==0xa1bf771791afdcf0ull && psBytes==104;
}

// Program pairs from the PC material library. These all use XYZ, normal,
// UV. Directional uses vertex lighting only. The lamp adds an emissive texture.
inline LitMaterial litProgram(uint64_t vs,size_t vsBytes,uint64_t ps,size_t psBytes,
                              bool write,bool blend,bool test) {
    if (vs==0x15b156ecb7de10aaull && vsBytes==60 &&
        ps==0x72ff24ebd721eea8ull && psBytes==28) return validateLighting(LitMaterial::Texture,write,blend,test);
    if (write && blend && test && vs==0x5a49d70dac0475aaull && vsBytes==512 &&
        ps==0xb20adcd636eb7f43ull && psBytes==128) return LitMaterial::Window;
    if (vs==0x70ed53dd92a2bd92ull && vsBytes==244 && ps==0x07aeaa6f7e326bf5ull && psBytes==144)
        return validateLighting(LitMaterial::Lamp,write,blend,test);
    if (vs==0x9995ea40b0116298ull && vsBytes==284 && ps==0x12ac2783e5b09938ull && psBytes==32)
        return validateLighting(LitMaterial::Directional,write,blend,test);
    if (vs==0x04cd46f44722a583ull && vsBytes==472 && ps==0xa1bf771791afdcf0ull &&
        psBytes==104) return validateLighting(LitMaterial::Driver,write,blend,test);
    if (vs==0x3812bc5f3d75c402ull && vsBytes==260 && ps==0xa1bf771791afdcf0ull &&
        psBytes==104) return validateLighting(LitMaterial::Scaled,write,blend,test);
    if (vs==0x0441f3b45a1db753ull && vsBytes==264 && ps==0xa1bf771791afdcf0ull && psBytes==104)
        return validateLighting(LitMaterial::Sheared,write,blend,test);
    if (diffuseProgram(vs,vsBytes,ps,psBytes))
        return validateLighting(LitMaterial::Diffuse,write,blend,test);
    if (vs==0x457fce756f1b41bfull && vsBytes==528 && ps==0xd4b64292582e32cdull && psBytes==124)
        return validateLighting(LitMaterial::Specular,write,blend,test);
    return LitMaterial::None;
}
}
