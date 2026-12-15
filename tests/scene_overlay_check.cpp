#include "../runtime/scene/overlay.h"
#include "../runtime/scene/material_batch.h"
#include "../runtime/render/hud_boundary.h"
#include <cassert>
#include <initializer_list>

int main() {
    using namespace fo2scene;
    using O=Overlay;
    MaterialRoutes routes{false,false,false,false,true};
    assert(routes.accepts(24) && routes.accepts(28) && routes.accepts(40) && routes.accepts(32) && routes.accepts(36));
    constexpr uint64_t hud=0xe539ac0c9672e9baull,mod=0x12ac2783e5b09938ull;
    float w[]={0,0,0,1};
    for (auto k:{O::Modulate,O::Color,O::Flare,O::Masked}) {
        unsigned stride=k==O::Masked ? 28 : 24;
        assert(validateOverlay(k,stride,w,false)==k);
        assert(validateOverlay(k,stride,w,true)==O::None);
        assert(validateOverlay(k,32,w,false)==O::None);
        assert(validateOverlay(k,stride,nullptr,false)==O::None);
    }
    for (auto k:{O::Visibility,O::AlphaVisibility,O::Filter}) {
        assert(validateOverlay(k,24,nullptr,true)==k);
        assert(validateOverlay(k,24,w,false)==O::None);
        assert(validateOverlay(k,36,w,true)==(k==O::Visibility ? k : O::None));
    }
    assert(validateOverlay(O::AlphaVisibility,28,w,true)==O::None);
    assert(validateOverlay(O::Visibility,36,w,true)==O::Visibility);
    assert(validateOverlay(O::Visibility,36,w,false)==O::None);
    assert(overlayProgram(0x89c0c132d0ba3e6full,60,0x2840df38f6960ecaull,20,36,w,true)==O::Visibility);
    assert(overlayProgram(0x89c0c132d0ba3e6full,60,0x2840df38f6960ecaull,20,36,w,false)==O::None);
    assert(validateOverlay(O::Visibility,40,w,true)==O::Visibility);
    assert(validateOverlay(O::Filter,32,w,true)==O::None);
    assert(fo2render::hudTextureBoundary(true,false,true));
    assert(!fo2render::hudTextureBoundary(true,true,true));
    assert(!fo2render::hudTextureBoundary(false,false,true));
    assert(!fo2render::hudTextureBoundary(true,false,false));
    assert(overlayProgram(hud,84,mod,32,24,w,false)==O::Modulate);
    assert(overlayProgram(hud,84,mod,32,24,w,true)==O::None);
    assert(overlayProgram(hud,84,mod,31,24,w,false)==O::None);
    assert(fo2render::knownHudBoundary(hud,84,mod,32,w,true,true,false,true));
    assert(!fo2render::knownHudBoundary(hud,84,mod,32,w,true,false,false,true));
    assert(!fo2render::knownHudBoundary(hud,84,mod,32,w,true,true,true,true));
    assert(!fo2render::knownHudBoundary(hud,84,mod,32,w,true,true,false,false));
    assert(overlayProgram(0x4743c644fa6274c5ull,84,0x91e5412692f751b8ull,52,28,w,false)==O::Masked);
    assert(overlayProgram(0xa98a38246889657eull,96,0x7e93d926fe2421f8ull,56,24,w,false)==O::Flare);
    assert(overlayProgram(0x488d873fd27d9afdull,60,0x3db0c8705d775f5dull,20,24,w,false)==O::Color);
    assert(overlayProgram(0x3257ea8364e9f8c9ull,60,0x2840df38f6960ecaull,20,32,w,true)==O::Visibility);
    assert(overlayProgram(0x5b4db692a310dc3aull,72,0xdccf8b9407c8dfaaull,40,24,w,true)==O::AlphaVisibility);
    assert(overlayProgram(0xa4b3bce3a7b185d4ull,72,0x9bb09bbd0262298dull,40,32,w,true)==O::AlphaVisibility);
    assert(overlayProgram(0xa4b3bce3a7b185d4ull,72,0x9bb09bbd0262298dull,40,24,w,true)==O::None);
    assert(overlayProgram(0xa4b3bce3a7b185d4ull,72,0x9bb09bbd0262298dull,40,32,w,false)==O::None);
    w[2]=1;
    assert(validateOverlay(O::Modulate,24,w,false)==O::None);
    assert(overlayProgram(hud,84,mod,32,24,w,false)==O::None);
    w[2]=NAN;
    assert(validateOverlay(O::Modulate,24,w,false)==O::None);
    assert(overlayProgram(hud,84,mod,32,24,w,false)==O::None);
    assert(overlayProgram(0xf568c1c5e006026bull,56,0x9ad06a3ba9dc196bull,32,24,nullptr,true)==O::Filter);
    assert(overlayProgram(0x55dd272696b96819ull,72,0x2840df38f6960ecaull,20,40,w,true)==O::Visibility);
    assert(overlayProgram(0x55dd272696b96819ull,72,0x2840df38f6960ecaull,20,24,w,true)==O::None);
}
