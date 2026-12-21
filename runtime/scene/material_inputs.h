#pragma once
#include "lit_material.h"
#include "overlay.h"
#include "sprites.h"
#include "vehicle_pass.h"

namespace fo2scene {
// A bit represents a texture slot in the scene program. The backend supplies
// the actual resources in command order, including any intervening uploads.
struct TextureView {
    unsigned width, height, faces;
    bool renderTarget, depth, aliasesOutput;
};
struct MaterialInputs {
    unsigned sampled=0, cubes=0, allowTargets=0, square=0, allowUnbound=0;

    constexpr bool accepts(unsigned slot,TextureView view) const {
        if (slot>=4 || !view.width || !view.height || view.depth || view.aliasesOutput) return false;
        const unsigned bit=1u<<slot;
        return (sampled&bit) && view.faces==((cubes&bit) ? 6u : 1u) &&
               (!view.renderTarget || (allowTargets&bit)) &&
               (!(square&bit) || view.width==view.height);
    }
};
// Two scrolling normal maps and two square environment cubes.
inline constexpr MaterialInputs waterInputs{15,12,12,12};
constexpr MaterialInputs materialInputs(Sprite sprite) {
    return sprite==Sprite::None ? MaterialInputs{} : MaterialInputs{1};
}
constexpr MaterialInputs materialInputs(LitMaterial lit) {
    switch (lit) {
        case LitMaterial::Lamp: return {7,2};
        case LitMaterial::Window: return {3,2,2};
        case LitMaterial::Texture: return {1,0,1}; // Includes track video screens.
        case LitMaterial::Directional: return {1};
        case LitMaterial::Driver:
        case LitMaterial::Scaled:
        case LitMaterial::Sheared:
        case LitMaterial::Diffuse:
        case LitMaterial::Specular: return {3,2};
        case LitMaterial::None: return {};
    }
    return {};
}
constexpr MaterialInputs materialInputs(VehiclePass pass) {
    switch (pass) {
        case VehiclePass::FadedPaint: return {15,10,10};
        // Reflective panes can omit the base map. Keep the environment cube
        // mandatory and reject unresolved handles in bindMaterialInputs.
        case VehiclePass::Window: return {3,2,2,0,1};
        case VehiclePass::Glass: return {2,2,2};
        case VehiclePass::ShadowProjection: return {15,0,15,15};
        case VehiclePass::DriverMask:
        case VehiclePass::ShadowMask:
        case VehiclePass::None: return {};
    }
    return {};
}
constexpr MaterialInputs materialInputs(Overlay pass) {
    switch (pass) {
        case Overlay::Color:
        case Overlay::Visibility:
        case Overlay::None: return {};
        // An orthographic fade can deliberately sample the default black image.
        case Overlay::Modulate: return {1,0,0,0,1};
        case Overlay::AlphaVisibility:
        case Overlay::PostLuma:
        case Overlay::PostCopy:
        case Overlay::PostThreshold:
        case Overlay::Filter: return {1,0,1};
        case Overlay::PostBox:
        case Overlay::PostHighpass: return {15,0,15};
        case Overlay::PostRemap: return {3,0,1};
        case Overlay::PostCombine:
        case Overlay::PostMask:
        case Overlay::Masked:
        case Overlay::Flare: return {3,0,3};
    }
    return {};
}
}
