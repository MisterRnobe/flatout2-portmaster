#pragma once
#include "texture_storage.h"
#include "../compat/pixels.h"
#include "../guest/backend_compat.h"

namespace fo2metal {
using namespace fo2guest::gfx;
inline std::shared_ptr<TextureData> makeTexture(uint32_t w,uint32_t h,uint32_t levels,uint32_t faces,
    D3DFORMAT format,DWORD usage,D3DPOOL pool,std::shared_ptr<Renderer> renderer,TextureInit init=TextureInit::Full) {
  auto spec=fo2guest::textureDescriptor(format,usage,pool);
  return std::make_shared<TextureData>(w,h,levels,faces,spec,std::move(renderer),init);
}
inline HRESULT describeTexture(const TextureData& data,uint32_t level,D3DSURFACE_DESC* d) {
  if (!d || level>=data.image->levels) return D3DERR_INVALIDCALL;
  *d={};
  d->Format=data.descriptor.formatTag;
  d->Type=D3DRTYPE_SURFACE;
  d->Usage=data.descriptor.usageTag;
  d->Pool=data.descriptor.poolTag;
  d->MultiSampleType=D3DMULTISAMPLE_NONE;
  d->Width=data.width(level);
  d->Height=data.height(level);
  return D3D_OK;
}
}
