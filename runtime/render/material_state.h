#pragma once
#include "material_parameters.h"
#include "../scene/lit_material.h"
#include "../scene/overlay.h"
#include "../scene/sprites.h"

namespace fo2render {
enum class VehicleSurface { Glass, Window, LitWindow, FadedPaint };

// Draw builders only see material properties. Different passes can give
// the same incoming value different meanings (e.g. tint and bone scale).
struct MaterialState {
    using Row=std::array<float,4>;
    std::array<float,16> projectionMatrix{},skinProjection{};
    std::array<float,12> world{},ambient{};
    Row eye{},lightingScale{},direction{},sunlight{},highlight{},tint{},fresnel{};
    std::array<float,16> taps{};
    std::array<float,219*4> bones{};
    Row intensity{},visibility{},filterWeight{};
    LitPixelParameters light{};
    struct PostParameters {
        Row scaleOrCutoff{},gain{},luminance{};
    } post;
    Row waterTime{},waterEncoding{};
    std::array<float,8> waves{};
    std::array<float,16> waterFrustum{};
    WaterParameters water() const {
        WaterParameters p{};
        copy(p.clip,projectionMatrix);
        copy(p.eye,eye);
        copy(p.time,waterTime);
        copy(p.waves,waves);
        copy(p.encoding,waterEncoding);
        copy(p.frustum,waterFrustum);
        return p;
    }

    const float* clip(bool skin=false) const {
        return skin ? skinProjection.data() : projectionMatrix.data();
    }
    template<class T,class U> static void copy(T& dst,const U& src) {
        static_assert(sizeof dst==sizeof src);
        std::memcpy(&dst,&src,sizeof dst);
    }
    SpriteParameters sprite(fo2scene::Sprite kind) const {
        SpriteParameters p{};
        copy(p.clip,projectionMatrix);
        if (kind==fo2scene::Sprite::Tinted2x) copy(p.tint,tint);
        return p;
    }
    OverlayParameters overlay(fo2scene::Overlay pass) const {
        using O=fo2scene::Overlay;
        OverlayParameters p{};
        if (pass==O::Filter) p.filterWeight=filterWeight;
        else p.clip=projectionMatrix;
        if (pass==O::Visibility || pass==O::AlphaVisibility) p.visibility=visibility;
        return p;
    }
    VehicleParameters vehicle(VehicleSurface surface) const {
        VehicleParameters p{};
        copy(p.clip,projectionMatrix);
        copy(p.world,world);
        copy(p.eye,eye);
        p.facingBase=lightingScale[2];
        if (surface==VehicleSurface::LitWindow || surface==VehicleSurface::FadedPaint)
            copy(p.ambient,ambient);
        copy(p.highlight,highlight);
        const bool glass=surface==VehicleSurface::Glass;
        if (glass) p.transmission=tint[3];
        copy(p.fresnel,glass ? fresnel : tint);
        return p;
    }
    DriverParameters driver() const {
        DriverParameters p{};
        copy(p.clip,skinProjection);
        copy(p.boneScale,tint);
        copy(p.ambient,ambient);
        p.ambientW=lightingScale[2];
        copy(p.bones,bones);
        return p;
    }
    ShadowMaskParameters mask() const {
        ShadowMaskParameters p{};
        copy(p.clip,projectionMatrix);
        copy(p.intensity,tint);
        return p;
    }
    ShadowProjectionParameters projection() const {
        ShadowProjectionParameters p{};
        copy(p.clip,projectionMatrix);
        copy(p.taps,taps);
        return p;
    }
    LitVertexParameters lighting(fo2scene::LitMaterial kind) const {
        using K=fo2scene::LitMaterial;
        LitVertexParameters p{};
        copy(p.clip,projectionMatrix);
        copy(p.world,world);
        copy(p.ambient,ambient);
        p.ambientW=lightingScale[2];
        if (kind==K::Directional || kind==K::Specular) copy(p.direction,direction);
        if (kind==K::Directional) {
            copy(p.sunlight,sunlight);
            p.diffuseFloor=lightingScale[0];
        } else if (kind==K::Specular) {
            copy(p.eye,eye);
            copy(p.highlight,highlight);
            p.specularCutoff=tint[3];
        } else if (kind==K::Scaled || kind==K::Sheared) p.verticalFactor=tint[3];
        return p;
    }
    const Row& driverIntensity() const { return intensity; }
    const Row& weight() const { return filterWeight; }
    const LitPixelParameters& modulation() const { return light; }
};
}
