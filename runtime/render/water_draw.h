#pragma once
#include "resolved_object.h"
#include "water.h"
#include "../scene/material_bindings.h"

namespace fo2render {
// The scene draw already owns its targets and raster state. Pin the four
// images and samplers directly there, alongside the reflection camera.
// Keep the ordered geometry and shader rows until the graph consumes them.
struct WaterDraw {
    MaterialGeometry geometry;
    fo2scene::MaterialBatch range;
    WaterParameters parameters;

    static constexpr unsigned waveMask=0x3;
    static_assert((fo2scene::waterInputs.sampled & ~fo2scene::waterInputs.cubes)==waveMask);

    bool prepare(const ResolvedObject& source,Draw& draw,DebugView view,bool capture) {
        if (!fo2scene::bindMaterialInputs(source.bindings,draw,fo2scene::waterInputs)) return false;
        range=source.range;
        geometry=source.bindings.materialGeometry(range.indexed);
        parameters=source.properties.water();
        const auto* clip=source.properties.clip();
        draw.debugProjection=view==DebugView::Off ? DebugProjection{} : extractDebugProjection(clip);
        draw.waterBasisValid=capture && (view==DebugView::SSR || view==DebugView::SSRMask) &&
            draw.debugProjection.valid && waterViewBasis(clip,draw.waterBasis);
        return true;
    }
};
}
