#include "texture_storage.h"

using namespace fo2render;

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
fo2render::PixelTarget backendSurfacePixels(BackendSurface* resource) {
  auto* s=static_cast<fo2metal::SurfaceStorage*>(resource);
  return {s->data,s->face,s->level};
}

bool backendCanCopyTexture(const BackendTexture* source,const BackendTexture* destination) {
  if (!source || !destination) return false;
  auto& a=*static_cast<const fo2metal::TextureData*>(source);
  auto& b=*static_cast<const fo2metal::TextureData*>(destination);
  return a.format==b.format && a.descriptor.formatTag==b.descriptor.formatTag && a.image->width==b.image->width &&
         a.image->height==b.image->height && a.image->faces==b.image->faces &&
         a.image->levels==b.image->levels && !a.image->depth && !b.image->depth &&
         (!b.guestDXT || (a.guestDXT && a.guestDXT->format==b.guestDXT->format));
}
bool backendCopyTexture(const BackendTexture* source,BackendTexture* destination) {
  if (!backendCanCopyTexture(source,destination)) return false;
  if (source==destination) return true;
  auto& a=*static_cast<const fo2metal::TextureData*>(source);
  auto& b=*static_cast<fo2metal::TextureData*>(destination);
  for (size_t i=0;i<a.mappings.size();++i)
    if (a.mappings[i] || b.mappings[i]) return false;
  a.materialize();
  if (b.guestDXT && a.guestDXT!=b.guestDXT) {
    if (a.guestDXT->data.size()!=a.raw.size() || b.guestDXT->data.size()!=a.raw.size())
      return false;
    for (size_t i=0;i<a.raw.size();++i)
      if (a.guestDXT->data[i].size()!=b.guestDXT->data[i].size()) return false;
    for (size_t i=0;i<a.raw.size();++i) {
      const auto& blocks=a.guestDXT->data.at(i);
      auto& dst=b.guestDXT->data.at(i);
      std::copy(blocks.begin(),blocks.end(),dst.begin());
    }
  }
  b.image->blocks.reset();
  b.raw=a.raw;
  b.image->rgba=a.image->rgba;
  b.account();
  b.image->trackMaterial=a.image->trackMaterial;
  ++b.image->version;
  return true;
}
bool backendCanTransfer(const fo2render::SurfaceTransfer& transfer,const BackendSurface* source,
                        const BackendSurface* destination) {
  using Kind=fo2render::SurfaceTransfer::Kind;
  if (!source || !destination || source==destination || !transfer.valid(*source->view,*destination->view))
    return false;
  auto& src=*static_cast<const fo2metal::SurfaceStorage*>(source);
  auto& dst=*static_cast<const fo2metal::SurfaceStorage*>(destination);
  auto& a=*src.data;
  auto& b=*dst.data;
  if (&a==&b && src.face==dst.face && src.level==dst.level) return false;
  if (transfer.kind==Kind::Blit)
    return a.renderer && a.renderer==b.renderer && !b.guestDXT;
  if (transfer.kind==Kind::Readback)
    return a.renderer && !b.guestDXT && (b.format==PixelEncoding::BGRA8 || b.format==PixelEncoding::BGRX8 ||
                                       b.format==PixelEncoding::RGBA8);
  if (a.format!=b.format || a.descriptor.formatTag!=b.descriptor.formatTag || (b.guestDXT && (!a.guestDXT || a.guestDXT->format!=b.guestDXT->format)))
    return false;
  if (!compressed(a.format) && !b.guestDXT) return true;
  // A partial block is valid only on the edge of both selected mips.
  auto aligned=[](const auto& r,const auto& view) {
    return !(r[0]%4 || r[1]%4) && (!(r[2]%4) || r[0]+r[2]==view.width) &&
           (!(r[3]%4) || r[1]+r[3]==view.height);
  };
  return aligned(transfer.source,*src.view) && aligned(transfer.destination,*dst.view);
}
bool backendTransfer(const fo2render::SurfaceTransfer& transfer,BackendSurface* source,BackendSurface* destination) {
  using Kind=fo2render::SurfaceTransfer::Kind;
  if (!backendCanTransfer(transfer,source,destination)) return false;
  auto& src=*static_cast<fo2metal::SurfaceStorage*>(source);
  auto& dst=*static_cast<fo2metal::SurfaceStorage*>(destination);
  auto& a=*src.data;
  auto& b=*dst.data;
  const auto si=src.face*a.image->levels+src.level,di=dst.face*b.image->levels+dst.level;
  if (a.mappings[si] || b.mappings[di]) return false;
  if (transfer.kind==Kind::Blit) {
    a.renderer->copy(src.view,dst.view,transfer.source.data(),transfer.destination.data(),transfer.linear);
    return true;
  }
  if (transfer.kind==Kind::Readback) {
    b.storeRGBA(dst.face,dst.level,a.renderer->read(src.view));
    ++b.image->version;
    return true;
  }
  const auto& r=transfer.source;
  const auto& d=transfer.destination;
  auto copyRegion=[&](const auto& input,auto& output,uint32_t srcPitch,uint32_t dstPitch,
                      uint32_t unit,uint32_t bytes) {
    const size_t from=size_t(r[1]/unit)*srcPitch+(r[0]/unit)*bytes;
    const size_t to=size_t(d[1]/unit)*dstPitch+(d[0]/unit)*bytes;
    if (from>=input.size() || to>=output.size()) throw std::runtime_error("Invalid surface storage");
    fo2render::copyUploadRows(output.data()+to,output.size()-to,dstPitch,input.data()+from,input.size()-from,
                             srcPitch,((r[2]+unit-1)/unit)*bytes,(r[3]+unit-1)/unit);
  };
  a.download(src.face,src.level);
  b.download(dst.face,dst.level);
  if (b.guestDXT)
    copyRegion(a.guestDXT->bytes(src.face,src.level),b.guestDXT->bytes(dst.face,dst.level),
               a.guestDXT->pitch(src.level),b.guestDXT->pitch(dst.level),4,b.guestDXT->blockBytes());
  const bool blocks=compressed(a.format);
  copyRegion(a.raw[si],b.raw[di],a.pitch(src.level),b.pitch(dst.level),blocks ? 4 : 1,
             blocks ? (a.format==PixelEncoding::BC1 ? 8 : 16) : bytesPerPixel(a.format));
  b.upload(dst.face,dst.level);
  return true;
}
