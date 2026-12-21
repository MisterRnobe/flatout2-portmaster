#pragma once
#include "image_storage.h"
#include "pixel_encoding.h"
#include "presentation.h"
#include "capabilities.h"

namespace fo2render {
struct PixelRegion { int32_t left,top,right,bottom; };
struct PixelAccess { uint8_t* bytes; uint32_t pitch; };
struct PixelInfo {
  TextureDescriptor descriptor;
  uint32_t width,height;
};
struct MappedPixels {
  virtual ~MappedPixels()=default;
  virtual bool finish()=0;
};
}

std::shared_ptr<BackendTexture> backendAllocateTexture(fo2render::CommandContext*,uint32_t width,
    uint32_t height,uint32_t levels,uint32_t faces,fo2render::TextureDescriptor,TextureInit=TextureInit::Full);
std::shared_ptr<BackendSurface> backendAllocateSurface(fo2render::CommandContext*,uint32_t width,
    uint32_t height,fo2render::TextureDescriptor);
bool backendPixelInfo(const fo2render::PixelTarget&,fo2render::PixelInfo&);
std::unique_ptr<fo2render::MappedPixels> backendMapPixels(const fo2render::PixelTarget&,
    fo2render::PixelAccess&,const fo2render::PixelRegion*,bool writable);
std::shared_ptr<BackendSurface> backendAttachment(fo2render::CommandContext*,bool depth);
std::shared_ptr<BackendSurface> backendCaptureFrame(fo2render::CommandContext*,fo2render::TextureDescriptor);
bool backendReadBackBuffer(fo2render::CommandContext*,BackendSurface*);
fo2render::TexturePolicy backendTexturePolicy(fo2render::CommandContext*);
