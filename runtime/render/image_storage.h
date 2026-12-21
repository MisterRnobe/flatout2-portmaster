#pragma once
#include "commands.h"
#include "frame_commands.h"
#include "pixel_storage.h"

struct CompressedTexture;
struct BackendTexture : fo2render::PixelStorage, std::enable_shared_from_this<BackendTexture> {
    // The guest may read the original DXT blocks after the handle retires.
    std::shared_ptr<CompressedTexture> guestDXT;
};
struct BackendSurface : std::enable_shared_from_this<BackendSurface> {
    explicit BackendSurface(std::shared_ptr<fo2render::Image> image) : view(std::move(image)) {}
    const std::shared_ptr<fo2render::Image> view;
};

bool backendCanCopyTexture(const BackendTexture*,const BackendTexture*);
bool backendCopyTexture(const BackendTexture*,BackendTexture*);
bool backendCanTransfer(const fo2render::SurfaceTransfer&,const BackendSurface*,const BackendSurface*);
bool backendTransfer(const fo2render::SurfaceTransfer&,BackendSurface*,BackendSurface*);
enum class TextureInit { Full, DecodedDXT, BlockChain };
std::shared_ptr<fo2render::Image> backendImage(BackendTexture*);
std::shared_ptr<BackendSurface> backendMip(BackendTexture*,unsigned face,unsigned level);
fo2render::PixelTarget backendSurfacePixels(BackendSurface*);
