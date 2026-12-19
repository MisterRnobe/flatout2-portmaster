#pragma once
#include "material_state.h"
#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace fo2render {
// Own only the active transposed matrices. Lighting and other material
// fields are inherited or overridden independently of the skeleton.
struct DriverPose {
    MaterialState::Row scale;
    std::array<float,16> clip;
    std::vector<float> bones;

    bool covers(unsigned offset,unsigned bytes) const {
        using M=MaterialState;
        const auto inside=[&](size_t base,size_t size) {
            return offset>=base && bytes<=size && offset-base<=size-bytes;
        };
        return inside(offsetof(M,tint),sizeof(M::tint)) ||
               inside(offsetof(M,skinProjection),sizeof(M::skinProjection)) ||
               inside(offsetof(M,bones),bones.size()*sizeof(float));
    }
    void apply(MaterialState& out) const {
        if (bones.empty() || bones.size()%16 || bones.size()>out.bones.size())
            throw std::logic_error("Invalid driver matrices");
        out.tint=scale;
        out.skinProjection=clip;
        std::copy(bones.begin(),bones.end(),out.bones.begin());
    }
};
}
