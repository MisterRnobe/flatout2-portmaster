#pragma once
#include "presentation.h"
#include "backend_controls.h"
#include "draw_packet.h"
#include "program_storage.h"
#include "state_update.h"
#include "raster_pass.h"
#include "material_pass.h"
#include "image_storage.h"
#include <vector>

namespace fo2render {
// Backend-owned objects. Commands borrow them until ordered retirement.
struct StateSnapshot {};
template<class Texture> struct SamplingOverrides;
using MaterialSampling=SamplingOverrides<BackendTexture>;

}
template<class T> std::shared_ptr<T> pinStorage(T* resource) {
    return resource ? resource->shared_from_this() : nullptr;
}
// A synchronous query keeps storage alive until the caller consumes it.
struct BackendBinding {
    std::shared_ptr<BackendTexture> texture;
    std::shared_ptr<BackendPipelineResource> pipeline;
    std::shared_ptr<BackendGeometry> geometry;
    uint32_t offset=0,stride=0;
};
bool backendReadBinding(const fo2render::CommandContext*,const fo2render::StateRead&,BackendBinding&);
bool backendReadState(const fo2render::CommandContext*,const fo2render::StateRead&,void*);
fo2render::RasterPass backendRasterPass(fo2render::CommandContext*);
void backendApplyState(fo2render::CommandContext*,const fo2render::StateUpdate&);
void backendClear(fo2render::CommandContext*,const fo2render::ClearRegion&,const fo2render::Scissor*);
void backendSubmit(fo2render::CommandContext*,const fo2render::DrawPacket&,const void* vertices=nullptr,const void* indices=nullptr,
                   const fo2render::MaterialSampling* sampling=nullptr);
void backendMaterialPass(fo2render::CommandContext*,fo2render::MaterialRun);
void backendMaterialBindings(fo2render::CommandContext*,fo2render::MaterialBindings*,bool restore);
void backendStateBlock(fo2render::CommandContext*,fo2render::StateSnapshot*,fo2render::BlockAction,
                       fo2render::StateScope scope=fo2render::StateScope::All);

std::shared_ptr<fo2render::StateSnapshot> backendAllocateSnapshot(fo2render::CommandContext*);
