#include "../runtime/scene/material_inputs.h"
#include <cassert>

int main() {
    using namespace fo2scene;
    constexpr TextureView flat{32,16,1,false,false,false},cube{16,16,6,false,false,false};
    constexpr TextureView mask{16,16,1,true,false,false};
    constexpr auto lit=materialInputs(LitMaterial::Lamp);
    static_assert(materialInputs(Overlay::Modulate).allowUnbound==1);
    static_assert(!materialInputs(Overlay::Modulate).accepts(0,cube));
    static_assert(!materialInputs(Overlay::Modulate).accepts(0,mask));
    static_assert(!materialInputs(Sprite::Modulate).allowUnbound && !lit.allowUnbound);
    static_assert(lit.accepts(0,flat) && lit.accepts(1,cube) && lit.accepts(2,flat));
    static_assert(!lit.accepts(1,flat) && !lit.accepts(0,cube) && !lit.accepts(3,flat));
    static_assert(!materialInputs(LitMaterial::Directional).accepts(1,cube));
    static_assert(materialInputs(VehiclePass::FadedPaint).accepts(3,cube));
    static_assert(!materialInputs(VehiclePass::FadedPaint).accepts(2,cube));
    static_assert(materialInputs(VehiclePass::DriverMask).sampled==0);
    static_assert(materialInputs(LitMaterial::Driver).accepts(1,cube));
    static_assert(materialInputs(LitMaterial::Window).accepts(1,cube));
    static_assert(materialInputs(VehiclePass::Glass).accepts(1,cube));
    static_assert(!materialInputs(VehiclePass::Glass).accepts(0,cube));
    static_assert(!materialInputs(Sprite::Modulate).accepts(0,mask));
    static_assert(!materialInputs(Overlay::Modulate).accepts(0,mask));
    static_assert(materialInputs(Overlay::Flare).accepts(1,mask));
    static_assert(materialInputs(Overlay::Filter).accepts(0,mask));
    static_assert(materialInputs(Overlay::Visibility).sampled==0);
    auto shadows=materialInputs(VehiclePass::ShadowProjection);
    for (unsigned i=0;i<4;i++) {
        assert(shadows.accepts(i,mask));
        assert(!shadows.accepts(i,flat));
        assert(!shadows.accepts(i,{16,16,1,true,true,false}));
        assert(!shadows.accepts(i,{16,16,1,true,false,true}));
        assert(!shadows.accepts(i,{0,0,1,false,false,false}));
    }
    assert(!shadows.accepts(32,mask));
}
