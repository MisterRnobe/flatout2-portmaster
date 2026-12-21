#include "texture_storage.h"

using namespace fo2render;

static fo2metal::PixelDevice& pixels(CommandContext* handle) {
  auto* device=dynamic_cast<fo2metal::PixelDevice*>(handle);
  if (!device) throw std::invalid_argument("Missing pixel device");
  return *device;
}

std::shared_ptr<BackendTexture> backendAllocateTexture(CommandContext* device,uint32_t w,uint32_t h,
    uint32_t levels,uint32_t faces,TextureDescriptor spec,TextureInit init) {
  return std::make_shared<fo2metal::TextureData>(w,h,levels,faces,spec,pixels(device).pixelRenderer(),init);
}
std::shared_ptr<BackendSurface> backendAllocateSurface(CommandContext* device,uint32_t w,uint32_t h,
                                                       TextureDescriptor spec) {
  auto data=backendAllocateTexture(device,w,h,1,1,spec);
  return std::make_shared<fo2metal::SurfaceStorage>(std::static_pointer_cast<fo2metal::TextureData>(data));
}
std::shared_ptr<BackendSurface> backendAttachment(CommandContext* device,bool depth) {
  return pixels(device).attachment(depth);
}
bool backendPixelInfo(const PixelTarget& target,PixelInfo& info) {
  auto* data=dynamic_cast<fo2metal::TextureData*>(target.storage.get());
  if (!data || target.face>=data->image->faces || target.level>=data->image->levels) return false;
  info={data->descriptor,data->width(target.level),data->height(target.level)};
  return true;
}
std::unique_ptr<MappedPixels> backendMapPixels(const PixelTarget& target,PixelAccess& out,
                                              const PixelRegion* rect,bool writable) {
  auto data=std::dynamic_pointer_cast<fo2metal::TextureData>(target.storage);
  if (!data) return {};
  auto lock=std::make_unique<fo2metal::PixelMapping>(std::move(data),target.face,target.level);
  if (!lock->begin(out,rect,writable)) return {};
  return lock;
}
std::shared_ptr<BackendSurface> backendCaptureFrame(CommandContext* device,TextureDescriptor spec) {
  const auto back=pixels(device).backBuffer();
  if (!back) return {};
  auto stage=backendAllocateSurface(device,back->view->width,back->view->height,spec);
  if (!stage || !backendReadBackBuffer(device,stage.get())) return {};
  return stage;
}
bool backendReadBackBuffer(fo2render::CommandContext* device,BackendSurface* to) {
  return backendTransfer({fo2render::SurfaceTransfer::Kind::Readback},
                         pixels(device).backBuffer().get(),to);
}
fo2render::TexturePolicy backendTexturePolicy(fo2render::CommandContext* device) {
  const auto r=pixels(device).pixelRenderer();
  return r ? r->texturePolicy() : fo2render::TexturePolicy{};
}
