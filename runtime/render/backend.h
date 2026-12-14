#pragma once
#include "draw_packet.h"
#include "geometry_storage.h"
#include "state_update.h"
#include "material_pass.h"
#include "pixel_storage.h"

namespace fo2render {
struct SceneImages;
// Backend-owned objects. Commands borrow them until ordered retirement.
struct CommandContext {};
struct StateSnapshot {};

}
struct BackendPipelineResource {
    const fo2render::StateField field;
};
struct BackendGeometry : fo2render::GeometryStorage {
    using GeometryStorage::GeometryStorage;
};
struct CompressedTexture;
struct BackendTexture : fo2render::PixelStorage {
    // The guest may read the original DXT blocks after the handle retires.
    std::shared_ptr<CompressedTexture> guestDXT;
};
struct BackendSurface {
    const std::shared_ptr<fo2render::Image> view;
};

void backendApplyState(fo2render::CommandContext*,const fo2render::StateUpdate&);
void backendPresent(fo2render::CommandContext*);
void backendClear(fo2render::CommandContext*,const fo2render::ClearRegion&,const fo2render::Scissor*);
void backendSubmit(fo2render::CommandContext*,const fo2render::DrawPacket&,const void* vertices=nullptr,const void* indices=nullptr);
void backendMaterialPass(fo2render::CommandContext*,const fo2render::MaterialPass&);
void backendStateBlock(fo2render::CommandContext*,fo2render::StateSnapshot*,fo2render::BlockAction,
                       fo2render::StateScope scope=fo2render::StateScope::All);
bool fo2DrawScene(fo2render::CommandContext*,const fo2scene::Packet&,const fo2render::SceneImages&);
bool backendCanCopyTexture(const BackendTexture*,const BackendTexture*);
bool backendCopyTexture(const BackendTexture*,BackendTexture*);
bool backendCanTransfer(const fo2render::SurfaceTransfer&,const BackendSurface*,const BackendSurface*);
bool backendTransfer(const fo2render::SurfaceTransfer&,BackendSurface*,BackendSurface*);
