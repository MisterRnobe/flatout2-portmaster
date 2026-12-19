#pragma once
#include "live.h"
#include "../render/resource_bindings.h"

namespace fo2scene {
// A submission owns texture identities and geometry revisions until its
// frame is consumed. Uploads to an image still follow FIFO ordering.
struct Submission {
    std::shared_ptr<const ShadowView> shadow;
    Shading material;
    fo2render::SceneImages images;
    Lighting lighting;
    Matrix camera=identity,projection{};
    std::vector<Item> items;
    // Synchronous previews have no queued frame and use their local view.
    std::optional<bool> raceVisible{};

    bool aliases(const std::shared_ptr<fo2render::Image>& target) const {
        auto overlaps=[&](const auto& image) {
            return fo2render::ResourceBindings::Texture{image}.aliases(target);
        };
        if (overlaps(images.base) || overlaps(images.detail)) return true;
        for (const auto& image:images.body) if (overlaps(image)) return true;
        if (shadow) for (const auto& image:shadow->leafTextures) if (overlaps(image)) return true;
        return false;
    }

    static std::optional<Submission> resolve(Packet&& packet,Resources& registry) {
        if (packet.items.empty()) return {};
        const auto& m=packet.material;
        fo2render::SceneImages images;
        if (m.baseColor) {
            images.base=registry.image(m.baseColor);
            if (!images.base) return {};
            for (const auto& item:packet.items) if (!item.mesh.uvOffset) return {};
        }
        if (m.unlit) {
            if (!images.base || m.detail || m.surface.layered || m.part!=VehiclePart::None ||
                m.tree || m.puddle || m.cutout) return {};
            for (const auto& item:packet.items)
                if (item.mesh.stride!=20 || item.mesh.uvOffset!=12) return {};
        }
        if (m.detail) {
            images.detail=registry.image(m.detail);
            if (!images.base || !images.detail) return {};
        }
        if (m.part!=VehiclePart::None) {
            if (!images.base || images.detail || m.surface.layered || m.puddle) return {};
            for (const auto& item:packet.items)
                if (!item.motionKey || !vehiclePartLayout(item.mesh)) return {};
            images.body[1]=registry.image(m.cubes[0],true);
            if (!images.body[1]) return {};
        } else if (m.surface.layered) {
            if (!images.base) return {};
            for (const auto& item:packet.items) if (!bodyLayout(item.mesh)) return {};
            images.body[0]=registry.image(m.damage);
            images.body[1]=registry.image(m.cubes[0],true);
            images.body[2]=registry.image(m.cubes[1],true);
            for (const auto& image:images.body) if (!image) return {};
        }
        for (auto& item:packet.items) item.detachBuffers();
        return Submission{std::move(packet.shadow),m,std::move(images),packet.lighting,
                          packet.camera,packet.projection,std::move(packet.items)};
    }
};
}
