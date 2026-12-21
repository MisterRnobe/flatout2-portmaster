#pragma once
#include "../scene/material_batch.h"
#include <stdexcept>

namespace fo2render { struct CommandContext; }

namespace fo2guest {
// Only a completed barrier can change the traversal tag. Pending material
// writes and the final restore must be sealed with the previous traversal.
class GroupScope {
    fo2render::CommandContext* owner=nullptr;
    uint8_t mode=0;
    fo2scene::MaterialTraversal order=fo2scene::MaterialTraversal::Ordinary;
public:
    explicit operator bool() const { return owner!=nullptr; }
    auto context() const { return owner; }
    auto rayOnly() const { return mode; }
    auto traversal() const { return order; }
    bool accepts(fo2render::CommandContext* context,uint8_t ray,bool recording) const {
        return owner && owner==context && mode==ray && !recording;
    }
    template<class Flush>
    void begin(fo2render::CommandContext* context,uint8_t ray,Flush flush) {
        if (owner || !context) throw std::logic_error("Invalid material group context");
        flush();
        owner=context;
        mode=ray;
    }
    template<class Flush>
    void traverse(fo2scene::MaterialTraversal next,Flush flush) {
        if (!owner) return;
        flush();
        order=next;
    }
    template<class Flush>
    void end(Flush flush) {
        flush();
        *this={};
    }
};
}
