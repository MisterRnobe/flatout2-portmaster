// Device and format conversion ends here. No guest interfaces are created
// for storage retained by the command stream or by a guest handle.
std::shared_ptr<BackendTexture> backendAllocateTexture(DeviceHandle* device,uint32_t w,uint32_t h,
    uint32_t levels,uint32_t faces,uint32_t usage,D3DFORMAT format,D3DPOOL pool,TextureInit init) {
  return std::make_shared<fo2metal::TextureData>(w,h,levels,faces,format,usage,pool,
      static_cast<fo2metal::Device*>(device)->renderer,init);
}
std::shared_ptr<fo2render::Image> backendImage(BackendTexture* texture) {
  return texture ? static_cast<fo2metal::TextureData*>(texture)->image : nullptr;
}
std::shared_ptr<BackendSurface> backendMip(BackendTexture* texture,unsigned face,unsigned level) {
  auto* data=static_cast<fo2metal::TextureData*>(texture);
  if (!data || face>=data->image->faces || level>=data->image->levels) return {};
  std::lock_guard<std::recursive_mutex> lock(data->surfaceMutex);
  auto& cached=data->surfaces[face*data->image->levels+level];
  auto storage=cached.lock();
  if (!storage) {
    storage=std::make_shared<fo2metal::SurfaceStorage>(data->shared_from_this(),face,level,true);
    cached=storage;
  }
  return storage;
}
std::shared_ptr<BackendSurface> backendPlainSurface(DeviceHandle* device,unsigned w,unsigned h,
                                                    D3DFORMAT format,D3DPOOL pool) {
  auto data=backendAllocateTexture(device,w,h,1,1,0,format,pool);
  return std::make_shared<fo2metal::SurfaceStorage>(std::static_pointer_cast<fo2metal::TextureData>(data));
}
std::shared_ptr<BackendSurface> backendAttachment(DeviceHandle* device,bool depth) {
  auto& state=static_cast<fo2metal::Device*>(device)->state;
  return depth ? state.depth : state.target;
}
fo2render::PixelTarget backendSurfacePixels(BackendSurface* resource) {
  auto* s=static_cast<fo2metal::SurfaceStorage*>(resource);
  return {s->data,s->face,s->level};
}
HRESULT backendDescribe(const fo2render::PixelTarget& target,D3DSURFACE_DESC* out) {
  auto* data=static_cast<fo2metal::TextureData*>(target.storage.get());
  if (!data || target.face>=data->image->faces) return D3DERR_INVALIDCALL;
  return data->desc(target.level,out);
}
HRESULT backendMap(const fo2render::PixelTarget& target,D3DLOCKED_RECT* out,const RECT* rect,
                   uint32_t flags,std::unique_ptr<GuestPixelMapping>& mapping) {
  auto data=std::static_pointer_cast<fo2metal::TextureData>(target.storage);
  if (!data || target.face>=data->image->faces || target.level>=data->image->levels)
    return D3DERR_INVALIDCALL;
  auto lock=std::make_unique<fo2metal::PixelMapping>(data,target.face,target.level);
  auto result=lock->begin(out,rect,flags);
  if (SUCCEEDED(result)) mapping=std::move(lock);
  return result;
}
std::shared_ptr<BackendPipelineResource> backendAllocateProgram(const uint32_t* tokens,bool vertex) {
  return std::make_shared<fo2metal::ShaderStorage>(tokens,vertex);
}
std::shared_ptr<BackendPipelineResource> backendAllocateDeclaration(const D3DVERTEXELEMENT9* elements) {
  return std::make_shared<fo2metal::DeclarationStorage>(elements);
}
HRESULT backendProgramData(BackendPipelineResource* storage,void* out,uint32_t* size) {
  if (!storage || !size) return E_POINTER;
  auto copy=[&](const auto& data) -> HRESULT {
    if (out && *size<data.size()) return D3DERR_INVALIDCALL;
    if (out) std::memcpy(out,data.data(),data.size()*sizeof(data[0]));
    *size=uint32_t(data.size());
    return D3D_OK;
  };
  if (storage->field==fo2render::StateField::Declaration)
    return copy(static_cast<fo2metal::DeclarationStorage*>(storage)->elements);
  return copy(static_cast<fo2metal::ShaderStorage*>(storage)->bytecode);
}
std::shared_ptr<fo2render::StateSnapshot> backendAllocateSnapshot(DeviceHandle* device) {
  return std::make_shared<fo2metal::RecordedState>(static_cast<fo2metal::Device*>(device));
}
bool backendReadBackBuffer(DeviceHandle* device,BackendSurface* to) {
  return backendTransfer({fo2render::SurfaceTransfer::Kind::Readback},
                         static_cast<fo2metal::Device*>(device)->back.get(),to);
}
