#pragma once
#include "texture_input.h"

namespace fo2metal {
inline DeviceHandle* currentDevice = nullptr;
// Guest interfaces have their own lifetime. Render state retains storage.
class BindingOwner {
  std::atomic<ULONG> owners{1};
protected:
  virtual ~BindingOwner() = default;
  virtual ULONG acquireOwner() { return ++owners; }
  virtual ULONG releaseOwner() {
    auto n = --owners;
    if (!n) delete this;
    return n;
  }
};
template <class T> class Ref : public T, public BindingOwner {
public:
  virtual ~Ref() = default;
  ULONG retain() { return acquireOwner(); }
  ULONG release() { return releaseOwner(); }
  HRESULT GetDevice(DeviceHandle **out) {
    if (!out || !currentDevice)
      return D3DERR_INVALIDCALL;
    *out = currentDevice;
    currentDevice->retain();
    return D3D_OK;
  }
};
template <class T> std::shared_ptr<T> adopt(T *p) {
  return std::shared_ptr<T>(p, [](T *q) {
    if (q)
      q->release();
  });
}
// Identity is needed only for a live guest interface. Texture and surface
// acquisition hold surfaceMutex through lookup and retain.
template<class T> struct InterfaceIndex {
  std::mutex mutex;
  std::map<const void*,T*> live;
  T* find(const void* storage) {
    std::lock_guard<std::mutex> guard(mutex);
    auto it=live.find(storage);
    return it==live.end() ? nullptr : it->second;
  }
  void set(const void* storage,T* wrapper) {
    std::lock_guard<std::mutex> guard(mutex);
    if (wrapper) live[storage]=wrapper;
    else live.erase(storage);
  }
};
inline InterfaceIndex<TextureHandle> textureInterfaces;
inline InterfaceIndex<SurfaceHandle> surfaceInterfaces;

struct GuestMapping {
  PixelMapping pixels;
  GuestMapping(std::shared_ptr<TextureData> data,uint32_t face,uint32_t level)
      : pixels(std::move(data),face,level) {}
  HRESULT begin(D3DLOCKED_RECT* out,const RECT* rect,DWORD flags) {
    if (!out) return D3DERR_INVALIDCALL;
    PixelRegion region{};
    if (rect) region={rect->left,rect->top,rect->right,rect->bottom};
    PixelAccess access{};
    if (!pixels.begin(access,rect ? &region : nullptr,!(flags&D3DLOCK_READONLY))) return D3DERR_INVALIDCALL;
    out->Pitch=access.pitch;
    out->pBits=access.bytes;
    return D3D_OK;
  }
  HRESULT finish() { return pixels.finish() ? D3D_OK : D3DERR_INVALIDCALL; }
};
inline TextureHandle* acquireTexture(const std::shared_ptr<TextureData>&);
class Surface : public Ref<SurfaceHandle> {
public:
  const std::shared_ptr<SurfaceStorage> storage;
  const std::shared_ptr<TextureData>& data;
  const uint32_t face,level;
  GuestMapping mapping;
  TextureHandle* container=nullptr;
  explicit Surface(std::shared_ptr<SurfaceStorage> s)
      : storage(std::move(s)),data(storage->data),face(storage->face),level(storage->level),mapping(data,face,level) {
    if (storage->textureChild) container=acquireTexture(data);
    surfaceInterfaces.set(storage.get(),this);
  }
  explicit Surface(std::shared_ptr<TextureData> d,uint32_t f=0,uint32_t l=0)
      : Surface(std::make_shared<SurfaceStorage>(std::move(d),f,l)) {}
  ULONG acquireOwner() override {
    std::lock_guard<std::recursive_mutex> lock(data->surfaceMutex);
    return BindingOwner::acquireOwner();
  }
  ULONG releaseOwner() override {
    // Keep the mutex alive even when this Release destroys the last surface
    // and its parent texture. Never read members after the base Release.
    auto owner = data;
    std::lock_guard<std::recursive_mutex> lock(owner->surfaceMutex);
    return BindingOwner::releaseOwner();
  }
  ~Surface() {
    surfaceInterfaces.set(storage.get(),nullptr);
    if (container)
      container->release();
  }
  HRESULT GetDesc(D3DSURFACE_DESC *d) override {
    return describeTexture(*data,level,d);
  }
  TextureHandle* acquireParent() override {
    if (container) container->retain();
    return container;
  }

};
inline HRESULT outputSurface(const std::shared_ptr<SurfaceStorage>& storage,SurfaceHandle** out) {
  if (!out) return E_POINTER;
  if (!storage) { *out=nullptr; return D3D_OK; }
  std::lock_guard<std::recursive_mutex> lock(storage->data->surfaceMutex);
  if (auto* wrapper=surfaceInterfaces.find(storage.get())) {
    wrapper->retain();
    *out=wrapper;
  } else {
    *out=new Surface(storage);
  }
  return D3D_OK;
}
template <class Interface> class Texture : public Ref<Interface> {

public:
  std::shared_ptr<TextureData> data;
  explicit Texture(std::shared_ptr<TextureData> d) : data(std::move(d)) {
    textureInterfaces.set(data.get(),this);
  }
  ULONG releaseOwner() override {
    auto owner=data;
    std::lock_guard<std::recursive_mutex> lock(owner->surfaceMutex);
    auto remaining=BindingOwner::releaseOwner();
    if (!remaining) textureInterfaces.set(owner.get(),nullptr);
    return remaining;
  }
  D3DRESOURCETYPE GetType() override {
    return data->image->faces == 6 ? D3DRTYPE_CUBETEXTURE : D3DRTYPE_TEXTURE;
  }
  DWORD SetLOD(DWORD value) override {
    auto old = data->lod;
    data->lod = value;
    return old;
  }
  DWORD GetLOD() override { return data->lod; }
  DWORD GetLevelCount() override {
    return data->image->levels;
  }
  HRESULT SetAutoGenFilterType(D3DTEXTUREFILTERTYPE f) override {
    data->filter = f;
    return D3D_OK;
  }
  D3DTEXTUREFILTERTYPE GetAutoGenFilterType() override {
    return data->filter.value_or(D3DTEXF_LINEAR);
  }
  void GenerateMipSubLevels();
  HRESULT GetLevelDesc(UINT level,
                                         D3DSURFACE_DESC *d) override {
    return describeTexture(*data,level,d);
  }
  HRESULT surface(uint32_t face, uint32_t level, SurfaceHandle **out) override {
    auto storage=std::static_pointer_cast<SurfaceStorage>(backendMip(data.get(),face,level));
    if (!out || !storage) return D3DERR_INVALIDCALL;
    return outputSurface(storage,out);
  }
  std::map<uint32_t,GuestMapping> mappings;
  HRESULT beginPixels(uint32_t face,uint32_t level,D3DLOCKED_RECT* out,const RECT* rect,DWORD flags) {
    if (face>=data->image->faces || level>=data->image->levels) return D3DERR_INVALIDCALL;
    auto [it,inserted]=mappings.try_emplace(face*data->image->levels+level,data,face,level);
    if (!inserted) return D3DERR_INVALIDCALL;
    auto result=it->second.begin(out,rect,flags);
    if (FAILED(result)) mappings.erase(it);
    return result;
  }
  HRESULT endPixels(uint32_t face,uint32_t level) {
    if (face>=data->image->faces || level>=data->image->levels) return D3DERR_INVALIDCALL;
    auto it=mappings.find(face*data->image->levels+level);
    if (it==mappings.end()) return D3DERR_INVALIDCALL;
    auto result=it->second.finish();
    mappings.erase(it);
    return result;
  }
};
using Texture2D = Texture<ImageHandle>;
using TextureCube = Texture<CubeHandle>;
// A surface holds its parent alive. Reuse that interface for queries even
// after the guest releases its own reference to the parent.
inline TextureHandle* acquireTexture(const std::shared_ptr<TextureData>& storage) {
  if (!storage) return nullptr;
  std::lock_guard<std::recursive_mutex> lock(storage->surfaceMutex);
  if (auto* wrapper=textureInterfaces.find(storage.get())) {
    wrapper->retain();
    return wrapper;
  }
  if (storage->image->faces==6) return new TextureCube(storage);
  return new Texture2D(storage);
}
template <class Interface> void Texture<Interface>::GenerateMipSubLevels() {
  for (unsigned f = 0; f < data->image->faces; ++f)
    data->download(f, 0);
  for (uint32_t face = 0; face < data->image->faces; ++face)
    for (uint32_t l = 1; l < data->image->levels; ++l) {
      auto &prev = data->image->rgba[face * data->image->levels + l - 1];
      auto &dst = data->image->rgba[face * data->image->levels + l];
      uint32_t w = data->width(l), h = data->height(l), pw = data->width(l - 1),
               ph = data->height(l - 1);
      for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x)
          for (unsigned c = 0; c < 4; ++c) {
            unsigned sum = 0;
            for (unsigned dy = 0; dy < 2; ++dy)
              for (unsigned dx = 0; dx < 2; ++dx)
                sum += prev[(size_t(std::min(ph - 1, y * 2 + dy)) * pw +
                             std::min(pw - 1, x * 2 + dx)) *
                                4 +
                            c];
            dst[(size_t(y) * w + x) * 4 + c] = sum / 4;
          }
    }
  ++data->image->version;
}
} // namespace fo2metal
