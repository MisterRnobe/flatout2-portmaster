#include "../runtime/scene/lit_material.h"
#include <initializer_list>
#include <cassert>

int main() {
    using namespace fo2scene;
    using Kind=LitMaterial;
    for (auto k:{Kind::Lamp,Kind::Directional,Kind::Driver}) {
        assert(validateLighting(k,false,true,false)==k);
        assert(validateLighting(k,true,true,false)==Kind::None);
        assert(validateLighting(k,false,false,false)==Kind::None);
        assert(validateLighting(k,false,true,true)==Kind::None);
    }
    for (unsigned flags=0;flags<8;++flags)
        assert(validateLighting(Kind::Window,flags&1,flags&2,flags&4)==
               (flags==7 ? Kind::Window : Kind::None));
    assert(validateLighting(Kind::Specular,true,true,false)==Kind::None);
    assert(validateLighting(Kind::Diffuse,true,true,false)==Kind::Diffuse);
    for (bool write:{true,false}) {
        assert(litProgram(0xa345e42ad3d8a7a9ull,232,0xa1bf771791afdcf0ull,104,
                          write,!write,true)==Kind::Diffuse);
        assert(litProgram(0x457fce756f1b41bfull,528,0xd4b64292582e32cdull,124,
                          write,!write,true)==Kind::Specular);
    }
    constexpr auto shear=0x0441f3b45a1db753ull,lit=0xa1bf771791afdcf0ull;
    assert(litProgram(shear,264,lit,104,true,true,true)==Kind::Sheared);
    assert(litProgram(shear,264,lit,104,true,true,false)==Kind::None);
    assert(litProgram(0xa345e42ad3d8a7a9ull,232,lit,104,true,true,false)==Kind::Diffuse);
    assert(litProgram(0x9995ea40b0116298ull,284,0x12ac2783e5b09938ull,32,false,true,false)==Kind::Directional);
    assert(litProgram(0x9995ea40b0116298ull,284,0x12ac2783e5b09938ull,32,true,true,false)==Kind::None);
    for (unsigned flags=0;flags<8;++flags)
        assert(litProgram(0x04cd46f44722a583ull,472,lit,104,flags&1,flags&2,flags&4)==
               (flags==1 || flags==2 ? Kind::Driver : Kind::None));
    assert(litProgram(0x04cd46f44722a583ull,472,lit,104,true,true,false)==Kind::None);
    assert(litProgram(0x3812bc5f3d75c402ull,260,lit,104,false,true,true)==Kind::Scaled);
    assert(litProgram(0x5a49d70dac0475aaull,512,0xb20adcd636eb7f43ull,128,true,true,true)==Kind::Window);
    assert(validateLighting(Kind::Texture,true,false,true)==Kind::Texture);
    assert(validateLighting(Kind::Texture,false,true,true)==Kind::Texture);
    assert(validateLighting(Kind::Texture,false,true,false)==Kind::None);
    assert(validateLighting(Kind::Texture,true,true,true)==Kind::None);
    assert(litProgram(0x15b156ecb7de10aaull,60,0x72ff24ebd721eea8ull,28,true,false,false)==Kind::Texture);
    assert(validateLighting(Kind::Texture,true,false,true)==Kind::Texture);
    assert(validateLighting(Kind::Texture,false,true,true)==Kind::Texture);
    assert(validateLighting(Kind::Texture,false,true,false)==Kind::None);
    assert(validateLighting(Kind::Texture,true,true,true)==Kind::None);
    assert(litProgram(0x15b156ecb7de10aaull,60,0x72ff24ebd721eea8ull,28,true,true,false)==Kind::None);
    constexpr auto lamp=0x70ed53dd92a2bd92ull,emission=0x07aeaa6f7e326bf5ull;
    assert(litProgram(lamp,244,emission,144,false,true,false)==Kind::Lamp);
    assert(litProgram(lamp,244,emission,144,true,true,false)==Kind::None);
    assert(litProgram(lamp,244,emission,144,false,true,true)==Kind::None);
    assert(litProgram(lamp,244,emission,104,false,true,false)==Kind::None);
    assert(litProgram(0xa345e42ad3d8a7a9ull,232,emission,144,false,true,false)==Kind::None);
    assert(litProgram(0xa345e42ad3d8a7a9ull,232,0xa1bf771791afdcf0ull,104,
                      false,true,false)==Kind::Diffuse);
}
