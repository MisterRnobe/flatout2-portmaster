#pragma once
#include "draw_state.h"
#include "material_state.h"
#include "../scene/material_batch.h"

namespace fo2render {
// Complete native inputs for one draw. No borrowed register spans, guest
// handles or dependence on a previously resolved object. Buffer contents
// still follow ordered uploads and must be consumed before the next write.
struct ResolvedObject {
    DrawState bindings;
    MaterialState properties;
    fo2scene::MaterialBatch range;
};
}
