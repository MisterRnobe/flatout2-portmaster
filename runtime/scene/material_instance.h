#pragma once
#include "material_batch.h"
#include <array>
#include <cstring>
#include <string_view>

namespace fo2scene {
// These single-pass materials are identified by their complete source.
// Names alone are ambiguous (two pro_lightmapped.sha variants exist).
struct MaterialPass {
    enum class Filter : uint8_t { Inherit, Nearest, Linear };
    struct Slot {
        uint8_t parameter=0xff;
        Filter minification=Filter::Inherit, magnification=Filter::Inherit;
        uint8_t clampAxes=0;
    };
    using Vector=std::array<float,4>;
    struct Constant {
        Vector value{};
        uint16_t slot=0;
        bool vertex=false;
    };
    // Shadow projection has four vertex taps and one pixel weight.
    std::array<Constant,5> constants{};
    unsigned constantCount=0;
    const Vector* constant(bool vertex,unsigned slot) const {
        for (unsigned i=0;i<constantCount;++i)
            if (constants[i].vertex==vertex && constants[i].slot==slot) return &constants[i].value;
        return nullptr;
    }
    GroupProgram program=GroupProgram::Unknown;
    std::array<Slot,4> slots{};
    uint8_t parameters=0;
};

inline GroupProgram materialProgram(std::string_view digest) {
#define FO2_MATERIAL(sha,program,label) if (digest==sha) return GroupProgram::program;
#include "../../config/material_programs.inc"
#undef FO2_MATERIAL
    return GroupProgram::Unknown;
}

// Texture IDs are borrowed for one submission. The render queue retains
// the underlying resources when it accepts the binding.
struct MaterialInstance {
    MaterialPass pass;
    std::array<uint32_t,4> textures{};
    // A runtime override belongs to this submission, never the shared pass.
    // Compare representations so signed zero and other bit patterns survive.
    bool resolveConstant(bool vertex,unsigned slot,const void* current,MaterialPass::Vector& out,
                         bool& overridden) const {
        const auto* initial=pass.constant(vertex,slot);
        if (!initial || !current) return false;
        overridden=std::memcmp(initial->data(),current,sizeof out)!=0;
        std::memcpy(out.data(),overridden ? current : initial->data(),sizeof out);
        return true;
    }
    bool texture(unsigned slot,uint32_t& value) const {
        if (slot>=pass.slots.size()) return false;
        const auto parameter=pass.slots[slot].parameter;
        if (parameter>=textures.size()) return false;
        value=textures[parameter];
        return true;
    }
};

// A single-pass material owns the description and current program pair.
// Device handles are borrowed until submission. The queue retains them.
// Texture arguments belong to the invocation, including explicit nulls.
struct MaterialEffect {
    MaterialPass pass;
    struct Stage {
        uint32_t program=0;
        bool linked=false;
    };
    Stage vertex{},pixel{};

    MaterialInstance bind(const std::array<uint32_t,4>& textures) const {
        return {pass,textures};
    }
    const Stage& link(bool vs,uint32_t program) {
        auto& stage=vs ? vertex : pixel;
        stage={program,true};
        return stage;
    }
};
}
