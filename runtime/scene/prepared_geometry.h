#pragma once
#include "submission.h"
#include "visibility.h"

namespace fo2scene {
// Only immutable arena data can be inspected ahead of the FIFO cursor.
// Textures, targets, material prefixes and GPU storage stay late-bound.
struct PreparedGeometry {
    std::vector<uint8_t> hidden;
    bool textured=true;

    static bool validUV(const Mesh& mesh) {
        return mesh.uvOffset && mesh.uvOffset%4==0 && mesh.uvOffset<=mesh.stride-8;
    }

    void prepare(const Submission& packet,Visibility& view,bool cull) {
        if (cull && !view.matches(packet.camera,packet.projection))
            view.reset(packet.camera,packet.projection);
        textured=true;
        hidden.clear();
        hidden.reserve(packet.items.size());
        for (const auto& item:packet.items) {
            textured&=validUV(item.mesh);
            // Identity meshes feed the probe. Water uses sampled depth.
            const bool test=cull && !packet.material.puddle && item.mesh.world!=identity;
            hidden.push_back(test && !view.visible(item));
        }
    }
};
}
