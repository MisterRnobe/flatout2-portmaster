#pragma once
#include "../render/draw_packet.h"
#include "../render/geometry_storage.h"
#include "state_update.h"
#include "../render/raster_pass.h"
#include "material_pass.h"
#include "../render/pixel_storage.h"
#include <vector>

namespace fo2render {
// Backend-owned objects. Commands borrow them until ordered retirement.
struct CommandContext {};
struct StateSnapshot {};
struct MaterialBindings;
template<class Texture> struct SamplingOverrides;
using MaterialSampling=SamplingOverrides<BackendTexture>;
inline constexpr unsigned materialSamplerKeys=12;

}
struct BackendPipelineResource {
    const fo2render::StateField field;
};
struct BackendGeometry : fo2render::GeometryStorage {
    using GeometryStorage::GeometryStorage;
};
// indexBytes is zero for a vertex stream, two or four for an index stream.
std::shared_ptr<BackendGeometry> backendAllocateGeometry(uint32_t bytes,unsigned indexBytes,bool dynamic);
struct CompressedTexture;
struct BackendTexture : fo2render::PixelStorage {
    // The guest may read the original DXT blocks after the handle retires.
    std::shared_ptr<CompressedTexture> guestDXT;
};
struct BackendSurface {
    const std::shared_ptr<fo2render::Image> view;
};

std::shared_ptr<BackendTexture> backendRetain(BackendTexture*);
std::shared_ptr<BackendPipelineResource> backendRetain(BackendPipelineResource*);
std::shared_ptr<BackendGeometry> backendRetain(BackendGeometry*);
std::shared_ptr<BackendSurface> backendRetain(BackendSurface*);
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
void backendPresent(fo2render::CommandContext*);
void backendClear(fo2render::CommandContext*,const fo2render::ClearRegion&,const fo2render::Scissor*);
void backendSubmit(fo2render::CommandContext*,const fo2render::DrawPacket&,const void* vertices=nullptr,const void* indices=nullptr,
                   const fo2render::MaterialSampling* sampling=nullptr);
void backendMaterialPass(fo2render::CommandContext*,fo2render::MaterialRun);
fo2render::MaterialBindings* backendCreateMaterialBindings(unsigned slots,const std::vector<uint32_t>& vertex,
                                                         const std::vector<uint32_t>& pixel);
fo2render::ProgramPair backendMaterialPrograms(const fo2render::MaterialBindings*);
bool backendVerifyMaterialPrograms(const fo2render::MaterialBindings*,const std::vector<uint32_t>& vertex,
                                   const std::vector<uint32_t>& pixel);
void backendDestroyMaterialBindings(fo2render::MaterialBindings*);
void backendMaterialBindings(fo2render::CommandContext*,fo2render::MaterialBindings*,bool restore);
void backendStateBlock(fo2render::CommandContext*,fo2render::StateSnapshot*,fo2render::BlockAction,
                       fo2render::StateScope scope=fo2render::StateScope::All);
bool backendCanCopyTexture(const BackendTexture*,const BackendTexture*);
bool backendCopyTexture(const BackendTexture*,BackendTexture*);
bool backendCanTransfer(const fo2render::SurfaceTransfer&,const BackendSurface*,const BackendSurface*);
bool backendTransfer(const fo2render::SurfaceTransfer&,BackendSurface*,BackendSurface*);
