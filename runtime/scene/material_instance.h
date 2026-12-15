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
}
