#pragma once
#include "../runtime/render/material_group.h"

namespace fo2test {
using namespace fo2render;
// No platform resource classes or guest state are needed for resolution.
struct LocalResources {
    using Texture=ResourceBindings::Texture;
    using Geometry=GeometryStorage;
    using Pipeline=ProgramId;

    Texture texture(Texture* t) const { return t ? *t : Texture{}; }
    VertexLayout layout(Pipeline*) const { return {}; }
    ProgramId program(Pipeline* p) const { return p ? *p : ProgramId{}; }
    ResourceBindings::Stream stream(Geometry* g) const {
        return g ? ResourceBindings::Stream{g->data,g->dynamic} : ResourceBindings::Stream{};
    }
    std::pair<std::shared_ptr<Buffer>,unsigned> indices(Geometry* g) const {
        return {g ? g->data : nullptr,g ? g->indexBytes : 0};
    }
};
}
