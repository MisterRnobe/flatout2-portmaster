#pragma once
#include "../render/pixel_input.h"
#include "../render/dxt_shadow.h"
#include "../render/pixel_encoding.h"
#include "../render/commands.h"
#include "../render/frame_commands.h"
#include "../render/reflection_mode.h"
#include "../render/track_surface.h"
#include <sys/resource.h>
#include <atomic>
#include <map>
#include <optional>
#include <mutex>
#include <stdexcept>

namespace fo2metal {

using namespace fo2render;

// Borrow only while the host session is active. Returned resources retain
// their own renderer and backing storage, independent of the current view.
struct PixelDevice {
  virtual std::shared_ptr<Renderer> pixelRenderer() const = 0;
  virtual std::shared_ptr<BackendSurface> attachment(bool depth) const = 0;
  virtual std::shared_ptr<BackendSurface> backBuffer() const = 0;
protected:
  ~PixelDevice() = default;
};

inline std::shared_ptr<Image> imageView(const std::shared_ptr<Image> &,
                                        unsigned, unsigned);
// Logical mip bytes owned by live TextureData objects. Excludes GPU storage,
// DXT blocks and images that outlive their TextureData through queued draws.
struct TextureStats {
  std::atomic<size_t> live{0},peak{0},raw{0},rgba{0},restored{0},blocks{0};
  void report() const {
    struct rusage usage{};
    getrusage(RUSAGE_SELF,&usage);
    std::fprintf(stderr,"[FO2 TEXMEM] live=%zu peak=%zu raw=%zu rgba=%zu restored=%zu blocks=%zu maxrss=%ld\n",
                 live.load(),peak.load(),raw.load(),rgba.load(),restored.load(),blocks.load(),usage.ru_maxrss);
  }
};
inline TextureStats* textureStats() {
  static auto* stats=std::getenv("FO2_TEXTURE_STATS") ? new TextureStats : nullptr;
  return stats;
}
struct SurfaceStorage;
struct TextureData final : BackendTexture {
  std::shared_ptr<TextureData> shared_from_this() {
    return std::static_pointer_cast<TextureData>(BackendTexture::shared_from_this());
  }
  uint32_t lod=0;
  std::optional<uint32_t> filter;
  std::vector<uint32_t> mappings;
  std::shared_ptr<Image> image = std::make_shared<Image>();
  std::shared_ptr<Renderer> renderer;
  const TextureDescriptor descriptor;
  const PixelEncoding format;
  mutable std::vector<Bytes> raw;
  mutable size_t countedRaw=0,countedRGBA=0;
  void account() const {
    auto* stats=textureStats();
    if (!stats) return;
    size_t r=0,c=0;
    for (auto& level:raw) r+=level.size();
    for (auto& level:image->rgba) c+=level.size();
    stats->raw+=r-countedRaw;
    stats->rgba+=c-countedRGBA;
    const size_t delta=r+c-countedRaw-countedRGBA;
    auto total=stats->live.fetch_add(delta)+delta;
    countedRaw=r;countedRGBA=c;
    auto high=stats->peak.load();
    while (high<total && !stats->peak.compare_exchange_weak(high,total)) {}
  }
  ~TextureData() {
    if (auto* stats=textureStats()) {
      stats->raw-=countedRaw;stats->rgba-=countedRGBA;
      stats->live-=countedRaw+countedRGBA;
    }
  }

  // Surface cache lookup/AddRef and final Release/erasure form one operation.
  // The game thread may query while the render thread unbinds a surface.
  std::recursive_mutex surfaceMutex;
  std::map<uint32_t,std::weak_ptr<SurfaceStorage>> surfaces;
  TextureData(uint32_t w, uint32_t h, uint32_t levels, uint32_t faces,
              TextureDescriptor desc, std::shared_ptr<Renderer> r,
              TextureInit init=TextureInit::Full)
      : renderer(std::move(r)), descriptor(desc), format(desc.encoding) {
    const auto f=format;
    if (!w || !h || w > 16384 || h > 16384 || levels>32 || (faces!=1 && faces!=6))
      throw std::runtime_error("Invalid texture dimensions");
    if (init!=TextureInit::Full && (faces!=1 || f!=PixelEncoding::RGBA8 ||
        (desc.renderTarget || desc.depth)))
      throw std::logic_error("Deferred storage requires a decoded 2D texture");
    if (!levels) {
      levels = 1;
      for (uint32_t x = std::max(w, h); x > 1; x >>= 1)
        ++levels;
    }
    image->width = w;
    image->height = h;
    image->levels = levels;
    image->faces = faces;
    image->depth = desc.depth;
    image->stencil = f == PixelEncoding::Depth24Stencil8 || f == PixelEncoding::Depth24FloatStencil8;
    mappings.resize(levels * faces);
    raw.resize(levels * faces);
    image->rgba.resize(levels * faces);
    for (uint32_t face = 0; face < faces; ++face)
      for (uint32_t level = 0; level < levels; ++level) {
        if (init==TextureInit::Full
#ifdef FO2_COMPACT_GUEST_MEMORY
            && !desc.renderTarget && !desc.depth
#endif
        )
          raw[face * levels + level].resize(pitch(level) * rows(level));
        if (!image->depth && init!=TextureInit::BlockChain)
          image->rgba[face * levels + level].resize(size_t(width(level)) *
                                                    height(level) * 4);
      }
    account();
  }
  uint32_t width(uint32_t l) const { return std::max(1u, image->width >> l); }
  uint32_t height(uint32_t l) const { return std::max(1u, image->height >> l); }
  uint32_t pitch(uint32_t l) const {
    return compressed(format)
               ? ((width(l) + 3) / 4) * (format == PixelEncoding::BC1 ? 8 : 16)
               : width(l) * bytesPerPixel(format);
  }
  uint32_t rows(uint32_t l) const {
    return compressed(format) ? (height(l) + 3) / 4 : height(l);
  }
  void identifyTrackSurface(uint32_t level,const Bytes& rgba) {
    if(level || image->faces!=1 || descriptor.renderTarget)return;
    static const bool rt=reflectionMode()==ReflectionMode::RT;
    if(rt)image->trackMaterial=trackSurface(width(0),height(0),rgba.data(),rgba.size());
  }
  void upload(uint32_t face, uint32_t level) {
    if (image->depth)
      return;
    auto &source = raw.at(face * image->levels + level);
    auto &dest = image->rgba.at(face * image->levels + level);
    if (compressed(format))
      dest =
          decodeDXT(format == PixelEncoding::BC1                            ? 1
                    : format == PixelEncoding::BC2Premultiplied || format == PixelEncoding::BC2 ? 3
                                                                     : 5,
                    width(level), height(level), source.data(), source.size());
    else
      for (uint32_t y = 0; y < height(level); ++y)
        convertRowToRGBA8(format, source.data() + size_t(y) * pitch(level),
                          dest.data() + size_t(y) * width(level) * 4,
                          width(level));
    identifyTrackSurface(level,dest);
    ++image->version;
  }
  bool accessible(uint32_t face,uint32_t level) const {
    return face<image->faces && level<image->levels && !image->depth &&
           !(descriptor.renderTarget || descriptor.depth) &&
           !mappings[face*image->levels+level];
  }
  bool uploadBlocks(std::vector<Bytes> astc={}) override {
    if (!renderer || !guestDXT || guestDXT->faces!=1 ||
        image->faces!=1 || guestDXT->levels!=image->levels || guestDXT->width!=image->width ||
        guestDXT->height!=image->height || format!=PixelEncoding::RGBA8) return false;
    const auto policy=renderer->texturePolicy();
    if (astc.empty() ? !policy.bc123 : (!policy.astcLdr4x4 || astc.size()!=image->levels)) return false;
    for (unsigned i=0;i<image->levels;++i) {
      if (!accessible(0,i)) return false;
      if (!astc.empty() && astc[i].size()!=size_t((width(i)+3)/4)*((height(i)+3)/4)*16) return false;
    }
    if (astc.empty()) {
      image->blockFormat=guestDXT->mode()==1 ? Image::Blocks::BC1 :
                         guestDXT->mode()==3 ? Image::Blocks::BC2 : Image::Blocks::BC3;
      image->blocks=std::shared_ptr<const std::vector<Bytes>>(guestDXT,&guestDXT->data);
    } else {
      image->blockFormat=Image::Blocks::ASTC4x4;
      image->blocks=std::make_shared<const std::vector<Bytes>>(std::move(astc));
    }
    for (auto& bytes:raw) Bytes().swap(bytes);
    for (auto& bytes:image->rgba) Bytes().swap(bytes);
    if (auto* stats=textureStats()) ++stats->blocks;
    account();
    ++image->version;
    return true;
  }
  // An uncommon CPU access converts the entire image back to the
  // writable storage used by locks, partial updates and mip generation.
  void materialize() const {
#ifdef FO2_COMPACT_GUEST_MEMORY
    // GPU attachments only need lockable storage on CPU access.
    // Allocate in native format, including every cubemap face. download()
    // populates the requested subresource from the GPU before a lock.
    if (descriptor.renderTarget || descriptor.depth) {
      if (raw.front().empty()) {
        for (unsigned face=0;face<image->faces;++face)
          for (unsigned level=0;level<image->levels;++level)
            raw[face*image->levels+level].resize(size_t(pitch(level))*rows(level));
        account();
      }
      return;
    }
#endif
    if (!image->blocks) {
      // Decoded DXT already has the guest byte order. Allocate writable
      // storage only on CPU access, preserving all other mips.
      if (raw.front().empty()) {
        for (unsigned i=0;i<image->levels;++i) {
          if (image->rgba[i].empty()) image->rgba[i].resize(size_t(width(i))*height(i)*4);
          raw[i]=image->rgba[i];
        }
        if (auto* stats=textureStats()) ++stats->restored;
        account();
      }
      return;
    }
    for (unsigned i=0;i<image->levels;++i) {
      // ASTC is lossy and only used for GPU sampling. CPU operations must
      // observe the original DXT values, including all untouched levels.
      const auto& blocks=guestDXT->data.at(i);
      raw[i]=decodeDXT(guestDXT->mode(),width(i),height(i),blocks.data(),blocks.size());
      image->rgba[i]=raw[i];
    }
    image->blocks.reset();
    if (auto* stats=textureStats()) ++stats->restored;
    account();
    ++image->version;
  }
  bool validRows(uint32_t face,uint32_t level,fo2render::PixelRows r) const {
    if (!accessible(face,level) || compressed(format) || guestDXT || !r.rows || !r.rowBytes ||
        r.first>=height(level) || r.rows>height(level)-r.first ||
        r.leftBytes>=pitch(level) || r.rowBytes>pitch(level)-r.leftBytes) return false;
    const auto unit=bytesPerPixel(format);
    return unit && r.leftBytes%unit==0 && r.rowBytes%unit==0;
  }
  bool readRows(uint32_t face,uint32_t level,fo2render::PixelRows r,void* dst,size_t bytes,uint32_t stride) override {
    if (!validRows(face,level,r)) return false;
    materialize();
    const auto& src=raw.at(face*image->levels+level);
    const auto offset=size_t(r.first)*pitch(level)+r.leftBytes;
    if (offset>=src.size()) return false;
    copyUploadRows(dst,bytes,stride,src.data()+offset,src.size()-offset,pitch(level),r.rowBytes,r.rows);
    return true;
  }
  bool uploadRows(uint32_t face,uint32_t level,fo2render::PixelRows r,const PixelUpload& payload) override {
    if (!validRows(face,level,r) || r.rows!=payload.rows || r.rowBytes!=payload.rowBytes) return false;
    materialize();
    auto& dst=raw.at(face*image->levels+level);
    const auto offset=size_t(r.first)*pitch(level)+r.leftBytes;
    if (offset>=dst.size()) return false;
    copyUploadRows(dst.data()+offset,dst.size()-offset,pitch(level),payload.pixels,payload.bytes,
                   payload.pitch,r.rowBytes,r.rows);
    upload(face,level);
    return true;
  }
  bool readLevel(uint32_t face,uint32_t level,void* dst,size_t bytes,uint32_t stride) override {
    if (!accessible(face,level)) return false;
    materialize();
    const auto& src=raw.at(face*image->levels+level);
    copyUploadRows(dst,bytes,stride,src.data(),src.size(),pitch(level),pitch(level),rows(level));
    return true;
  }
  bool uploadRGBA(uint32_t level,uint32_t w,uint32_t h,const uint8_t* pixels,size_t size) override {
    if (image->faces!=1 || !accessible(0,level) || !pixels || width(level)!=w ||
        height(level)!=h || size!=size_t(w)*h*4) return false;
    if (image->blocks || image->rgba[level].empty()) materialize();
    auto& bytes=image->rgba[level];
    std::memcpy(bytes.data(),pixels,size);
    if (raw[level].empty()) identifyTrackSurface(level,bytes);
    else storeRGBA(0,level,bytes);
    ++image->version;
    return true;
  }
  bool uploadLevel(uint32_t face,uint32_t level,const PixelUpload& payload) override {
    if (!accessible(face,level)) return false;
    materialize();
    auto& bytes=raw.at(face*image->levels+level);
    payload.copyTo(bytes.data(),bytes.size(),pitch(level),rows(level));
    upload(face,level);
    return true;
  }
  void storeRGBA(uint32_t face, uint32_t level, const Bytes &rgba) {
    if (raw.at(face * image->levels + level).empty()) materialize();
    auto &dest = raw.at(face * image->levels + level);
    if (format != PixelEncoding::BGRA8 && format != PixelEncoding::BGRX8 &&
        format != PixelEncoding::RGBA8)
      throw std::runtime_error("Unsupported render target readback format");
    if (rgba.size() != size_t(width(level)) * height(level) * 4)
      throw std::runtime_error("Readback size mismatch");
    for (size_t i = 0; i < rgba.size(); i += 4) {
      dest[i] = format == PixelEncoding::RGBA8 ? rgba[i] : rgba[i + 2];
      dest[i + 1] = rgba[i + 1];
      dest[i + 2] = format == PixelEncoding::RGBA8 ? rgba[i + 2] : rgba[i];
      dest[i + 3] = format == PixelEncoding::BGRX8 ? 255 : rgba[i + 3];
    }
    image->rgba[face * image->levels + level] = rgba;
    identifyTrackSurface(level,rgba);
  }
  void download(uint32_t face, uint32_t level) {
    materialize();
    if (descriptor.renderTarget)
      storeRGBA(face, level, renderer->read(imageView(image, face, level)));
  }
};
inline std::shared_ptr<Image> imageView(const std::shared_ptr<Image> &image,
                                        unsigned face, unsigned level) {
  if (!face && !level && image->faces == 1)
    return image;
  auto view = std::make_shared<Image>();
  view->parent = image;
  view->baseLevel = level;
  view->baseFace = face;
  view->width = std::max(1u, image->width >> level);
  view->height = std::max(1u, image->height >> level);
  view->depth = image->depth;
  view->stencil = image->stencil;
  return view;
}
struct SurfaceStorage final : BackendSurface {
  std::shared_ptr<SurfaceStorage> shared_from_this() {
    return std::static_pointer_cast<SurfaceStorage>(BackendSurface::shared_from_this());
  }
  const std::shared_ptr<TextureData> data;
  const uint32_t face,level;
  const bool textureChild;
  SurfaceStorage(std::shared_ptr<TextureData> d,uint32_t f=0,uint32_t l=0,bool child=false)
      : BackendSurface{imageView(d->image,f,l)},data(std::move(d)),face(f),level(l),textureChild(child) {}
};
// Only the ordered consumer accesses mappings. A pending transfer pins
// the parent and guards the selected subresource against concurrent copies.
class PixelMapping final : public MappedPixels {
  const std::shared_ptr<TextureData> data;
  const uint32_t face,level;
  bool writeLock=false,locked=false;
public:
  PixelMapping(std::shared_ptr<TextureData> d,uint32_t f,uint32_t l)
    : data(std::move(d)),face(f),level(l) {}
  PixelMapping(const PixelMapping&)=delete;
  ~PixelMapping() {
    if (locked) --data->mappings[face*data->image->levels+level];
  }
  bool begin(PixelAccess& access,const PixelRegion* rect,bool writable) {
    if (locked || !data || face>=data->image->faces || level>=data->image->levels) return false;
    int x=rect ? rect->left : 0, y=rect ? rect->top : 0;
    if (rect && (x<0 || y<0 || rect->right<=x || rect->bottom<=y ||
        uint32_t(rect->right)>data->width(level) || uint32_t(rect->bottom)>data->height(level))) return false;
    data->download(face,level);
    const auto pitch=data->pitch(level);
    const auto offset=compressed(data->format)
        ? size_t(y/4)*pitch+(x/4)*(data->format==PixelEncoding::BC1 ? 8 : 16)
        : size_t(y)*pitch+x*bytesPerPixel(data->format);
    const auto slot=face*data->image->levels+level;
    auto& raw=data->raw.at(slot);
    if (offset>=raw.size()) return false;
    access={raw.data()+offset,pitch};
    locked=true;
    ++data->mappings[slot];
    writeLock=writable;
    return true;
  }
  bool finish() override {
    if (!locked) return false;
    locked=false;
    --data->mappings[face*data->image->levels+level];
    if (writeLock) data->upload(face,level);
    return true;
  }
};
} // namespace fo2metal
