#pragma once
#include "state_update.h"
#include <array>
#include <algorithm>
#include <vector>

namespace fo2render {
// Mutable producer scratch. A published run references immutable fields
// and constant payloads protected by the same frame fence.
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
struct MaterialRun {
    const StateUpdate* fields=nullptr;
    unsigned count=0;
};

// Pages have stable addresses even when the owner vector grows. Only the
// producer advances the cursor, after sealing the preceding material pass.
class MaterialPages {
    static constexpr size_t capacity=2048;
    std::vector<std::unique_ptr<StateUpdate[]>> pages;
    size_t page=0,used=0;
public:
    MaterialRun store(const MaterialPass& pass) {
        if (!pass.count) return {};
        if (used+pass.count>capacity) { ++page; used=0; }
        if (page==pages.size()) pages.push_back(std::make_unique<StateUpdate[]>(capacity));
        auto* dst=pages[page].get()+used;
        std::copy_n(pass.fields.begin(),pass.count,dst);
        used+=pass.count;
        return {dst,pass.count};
    }
    void reset() { page=used=0; }
};
}
