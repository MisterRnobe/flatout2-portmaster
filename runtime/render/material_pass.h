#pragma once
#include "state_update.h"
#include <array>

namespace fo2render {
// A bounded run of material writes. The frame arena owns both the run and
// the constant data. Resource retirement and non-material commands split it.
struct MaterialPass {
    std::array<StateUpdate,16> fields{};
    unsigned count=0;

    bool append(const StateUpdate& u) {
        if (count==fields.size()) return false;
        using F=StateField;
        switch (u.field) {
        case F::VertexFloat: case F::PixelFloat:
            if (!u.data || u.slot>256 || u.value>256-u.slot) return false;
            break;
        case F::Sampler: if (u.slot>=16 || u.key>=16) return false; break;
        case F::Raster: if (u.key>=256) return false; break;
        case F::Texture: if (u.slot>=16) return false; break;
        case F::VertexProgram: case F::PixelProgram: break;
        default: return false;
        }
        fields[count++]=u;
        return true;
    }
};
static_assert(std::is_trivially_destructible_v<MaterialPass>);
}
