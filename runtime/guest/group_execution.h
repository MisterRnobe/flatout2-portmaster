#pragma once
#include "../compat/group_packet.h"
#include "graphics_state.h"

namespace fo2guest {
// Only the backend knows how to retain the concrete binding owners.
// The FIFO owns the final state update and its publication counters.
struct GroupState {
    gfx::GraphicsState& state;
    unsigned* publications;
};
GroupState bindGroupResources(fo2render::CommandContext*,const fo2render::ObjectMaterial&,
                              const fo2render::ObjectGeometry&);

// Also used on a private copy for tracing and input comparisons.
inline void applyGroupValues(gfx::GraphicsState& state,const fo2render::GroupPacket& group,
                             const fo2render::SceneObject& item) {
    group.materials[item.material].pipeline.resolve(state.pipeline);
    for (auto i=item.firstSlice;i<item.endSlice;++i) group.slices[i].apply(state.properties);
    for (auto i=item.firstGap;i<item.endGap;++i) {
        const auto& gap=group.gaps[i];
        state.unmapped.store(gap.vertex,gap.offset,gap.rows,gap.count);
    }
}

// The synchronous consumer must finish every segment, including trailing
// uploads, before the next FIFO command can observe the cumulative tail.
inline bool executeObjects(fo2render::CommandContext* context,const fo2render::GroupPacket& group,
                           fo2render::MaterialChecks* checks) {
    if (!group.publishState) {
        const auto object=backendResolveSingle(context,group);
        return fo2DrawScene(context,fo2render::SinglePacket{group,object,checks});
    }
    if (group.objects.empty()) throw std::logic_error("Missing material group tail");
    const auto defaults=backendMaterialDefaults(context);
    if (!fo2DrawScene(context,fo2render::ObjectPacket{group,defaults,checks})) return false;

    // Include restores after the last draw. Local sampling and pose overrides
    // are not inherited by the next group.
    const auto& tail=group.objects.back();
    auto target=bindGroupResources(context,group.materials[tail.material],tail.geometry);
    applyGroupValues(target.state,group,tail);
    for (auto k:group.raster) target.state.rs[k.key]=k.value;
    for (auto k:group.samplers) target.state.ss[k.slot][k.key]=k.value;
    if (target.publications) ++*target.publications;
    if (checks) {
        ++checks->publications;
        checks->rasterKeys+=unsigned(group.raster.size());
        checks->samplerKeys+=unsigned(group.samplers.size());
    }
    return true;
}
}
