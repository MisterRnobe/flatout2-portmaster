#include "../scene/coverage.h"
#include <sys/resource.h>
#include "../scene/strict.h"
#include "../scene/submission.h"
#include "../scene/sprites.h"
#include "../scene/material_batch.h"
#include "../scene/frontend.h"
#include "../scene/lit_material.h"
#include "../scene/diagnostics.h"
#include "../guest/dxt_shadow.h"
#include "../guest/surface_transfer.h"
#include "../guest/backend_compat.h"
#include "../guest/draw_range.h"
#include "../render/draw_state.h"
#include "../render/frame_graph.h"
#include "../guest/material_parameters.h"
#include "../guest/shader_registers.h"
#include "../guest/material_update.h"
#include <functional>
#include <tuple>
#include "../render/material_geometry.h"
#include "../render/reflection_mode.h"
#include "../render/commands.h"
#include "../render/diagnostic_ppm.h"
#include "../render/diagnostic_mark.h"
#include "../render/car_probe.h"
#include "../render/material_shader.h"
#include "../render/water.h"
#include "../render/water_replacement.h"
#include "../render/terrain_specular.h"
#include "../render/track_surface.h"
#include "../render/hud_boundary.h"
#include "../render/particle_strip.h"
#include "../render/row_upload.h"
#include "../render/command_payload.h"
#include "../render/shader_capture.h"
using namespace fo2guest::gfx;
#include "effects.h"
#include "vehicle_pass.h"
#include "overlay.h"
#ifndef FO2_NATIVE_ONLY
#include "shader_translation.h"
#include "shader_fixture.h"
#include "fixed_functions.h"
#endif
#include "pixels.h"
#include <SDL2/SDL.h>
#include <algorithm>
#include <atomic>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <sstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <stdexcept>
extern int fo2CheckMetalBridgeResetCPU();
extern void fo2CheckMetalBridgeState(DeviceHandle*);
extern void fo2CheckMetalDXTUploadCPU(fo2render::PixelTarget);
extern void fo2MetalPrepareWindow(void *);
extern void fo2MetalDestroyWindow();
extern bool fo2MetalRaceActive();
extern bool fo2MetalSSREnabled();
extern "C" uint32_t fo2WaterPhysicalAsset();
extern "C" int fo2OffcameraRayOnlyDraw();
static thread_local int metalRayOnly=0;
extern "C" int fo2MetalSetRayOnly(int value){int previous=metalRayOnly;metalRayOnly=value>=0&&value<=2?value:0;return previous;}
extern const char* fo2MetalWaterTraceLabel();
extern void fo2MetalSetDebugReady(bool);
static std::atomic<bool> derbyBenchmarkActive{false};
void fo2MetalStartDerbyBenchmark(){derbyBenchmarkActive.store(true);}
namespace fo2metal {
static void sampleDerbyFrame(bool interrupted){
  using Clock=std::chrono::steady_clock;
  static Clock::time_point start,previous;
  static std::vector<double> samples;
  const auto now=Clock::now();
  if(start==Clock::time_point{}||interrupted){
    start=previous=now;samples.clear();return;
  }
  double elapsed=std::chrono::duration<double>(now-start).count();
  double interval=std::chrono::duration<double,std::milli>(now-previous).count();
  previous=now;
  if(elapsed-interval/1000<5)return;
  samples.push_back(interval);
  if(elapsed<35)return;
  derbyBenchmarkActive.store(false);
  std::sort(samples.begin(),samples.end());
  const char* session=std::getenv("FO2_METAL_SESSION_DIR");
  if(!session)return;
  std::ofstream report(std::filesystem::path(session)/"derby-benchmark.json");
  report<<"{\"mode\":\""<<fo2render::reflectionModeName()<<"\",\"frames\":"<<samples.size()
        <<",\"median_frame_ms\":"<<samples[(samples.size()-1)/2]
        <<",\"p95_frame_ms\":"<<samples[size_t(std::ceil(samples.size()*.95))-1]<<"}\n";
  std::printf("[FO2 BENCH] %zu frames after warmup, report %s/derby-benchmark.json\n",samples.size(),session);
}
using namespace fo2render;
static DeviceHandle *currentDevice = nullptr;
static void *hostWindow = nullptr;
static uint32_t renderWidth = 1280, renderHeight = 800;
static std::atomic<uint32_t> presentCount{0};

static bool strictRace() {
  return fo2scene::strict::requested() &&
      fo2scene::strict::applies(fo2scene::live(),fo2MetalRaceActive(),fo2render::reflectionRTEnabled());
}
static std::atomic<bool> showFps{true}, screenshot{false};
static DiagnosticMarkQueue diagnosticMarks;
static const auto diagnosticMarkStarted=std::chrono::steady_clock::now();
static int64_t diagnosticUnixMs(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
static double diagnosticElapsedMs(){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-diagnosticMarkStarted).count();}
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
static float asFloat(DWORD value) {
  float f;
  std::memcpy(&f, &value, 4);
  return f;
}
static bool compressed(D3DFORMAT f) {
  return f >= D3DFMT_DXT1 && f <= D3DFMT_DXT5;
}
static std::shared_ptr<Image> imageView(const std::shared_ptr<Image> &,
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
static TextureStats* textureStats() {
  static auto* stats=std::getenv("FO2_TEXTURE_STATS") ? new TextureStats : nullptr;
  return stats;
}
struct SurfaceStorage;
struct TextureData final : BackendTexture, std::enable_shared_from_this<TextureData> {
  DWORD lod=0;
  D3DTEXTUREFILTERTYPE filter=D3DTEXF_LINEAR;
  TextureHandle* wrapper=nullptr; // non-owning, protected by surfaceMutex
  std::vector<uint32_t> mappings;
  std::shared_ptr<Image> image = std::make_shared<Image>();
  std::shared_ptr<Renderer> renderer;
  D3DFORMAT format;
  DWORD usage;
  D3DPOOL pool;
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
              D3DFORMAT f, DWORD u, D3DPOOL p, std::shared_ptr<Renderer> r,
              TextureInit init=TextureInit::Full)
      : renderer(r), format(f), usage(u), pool(p) {
    if (!w || !h || w > 16384 || h > 16384)
      throw std::runtime_error("Invalid texture dimensions");
    if (init!=TextureInit::Full && (faces!=1 || f!=D3DFMT_A8B8G8R8 ||
        (u&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL))))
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
    image->depth = (u & D3DUSAGE_DEPTHSTENCIL) != 0;
    image->stencil = f == D3DFMT_D24S8 || f == D3DFMT_D24FS8;
    mappings.resize(levels * faces);
    raw.resize(levels * faces);
    image->rgba.resize(levels * faces);
    for (uint32_t face = 0; face < faces; ++face)
      for (uint32_t level = 0; level < levels; ++level) {
        if (init==TextureInit::Full)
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
               ? ((width(l) + 3) / 4) * (format == D3DFMT_DXT1 ? 8 : 16)
               : width(l) * d3dFormatBytesPerPixel(format);
  }
  uint32_t rows(uint32_t l) const {
    return compressed(format) ? (height(l) + 3) / 4 : height(l);
  }
  void identifyTrackSurface(uint32_t level,const Bytes& rgba) {
    if(level || image->faces!=1 || (usage&D3DUSAGE_RENDERTARGET))return;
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
          decodeDXT(format == D3DFMT_DXT1                            ? 1
                    : format == D3DFMT_DXT2 || format == D3DFMT_DXT3 ? 3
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
           !(usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL)) &&
           !mappings[face*image->levels+level];
  }
  bool uploadBlocks(std::vector<Bytes> astc={}) override {
    if (!renderer || !guestDXT || guestDXT->faces!=1 ||
        image->faces!=1 || guestDXT->levels!=image->levels || guestDXT->width!=image->width ||
        guestDXT->height!=image->height || format!=D3DFMT_A8B8G8R8) return false;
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
    if (format != D3DFMT_A8R8G8B8 && format != D3DFMT_X8R8G8B8 &&
        format != D3DFMT_A8B8G8R8)
      throw std::runtime_error("Unsupported render target readback format");
    if (rgba.size() != size_t(width(level)) * height(level) * 4)
      throw std::runtime_error("Readback size mismatch");
    for (size_t i = 0; i < rgba.size(); i += 4) {
      dest[i] = format == D3DFMT_A8B8G8R8 ? rgba[i] : rgba[i + 2];
      dest[i + 1] = rgba[i + 1];
      dest[i + 2] = format == D3DFMT_A8B8G8R8 ? rgba[i + 2] : rgba[i];
      dest[i + 3] = format == D3DFMT_X8R8G8B8 ? 255 : rgba[i + 3];
    }
    image->rgba[face * image->levels + level] = rgba;
    identifyTrackSurface(level,rgba);
  }
  void download(uint32_t face, uint32_t level) {
    materialize();
    if (usage & D3DUSAGE_RENDERTARGET)
      storeRGBA(face, level, renderer->read(imageView(image, face, level)));
  }
  HRESULT desc(uint32_t level, D3DSURFACE_DESC *d) {
    if (!d || level >= image->levels)
      return D3DERR_INVALIDCALL;
    *d = {};
    d->Format = format;
    d->Type = D3DRTYPE_SURFACE;
    d->Usage = usage;
    d->Pool = pool;
    d->MultiSampleType = D3DMULTISAMPLE_NONE;
    d->Width = width(level);
    d->Height = height(level);
    return D3D_OK;
  }
};
static std::shared_ptr<Image> imageView(const std::shared_ptr<Image> &image,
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
struct SurfaceStorage final : BackendSurface, std::enable_shared_from_this<SurfaceStorage> {
  const std::shared_ptr<TextureData> data;
  const uint32_t face,level;
  const bool textureChild;
  SurfaceHandle* wrapper=nullptr; // protected by data->surfaceMutex
  SurfaceStorage(std::shared_ptr<TextureData> d,uint32_t f=0,uint32_t l=0,bool child=false)
      : BackendSurface{imageView(d->image,f,l)},data(std::move(d)),face(f),level(l),textureChild(child) {}
};
static TextureHandle* acquireTexture(const std::shared_ptr<TextureData>&);
// A mapping owns a subresource directly. It never acquires an extra
// texture/surface wrapper and cancellation releases the transfer barrier.
struct PixelMapping {
  const std::shared_ptr<TextureData> data;
  const uint32_t face,level;
  bool writeLock=false,locked=false;
  PixelMapping(std::shared_ptr<TextureData> d,uint32_t f,uint32_t l)
    : data(std::move(d)),face(f),level(l) {}
  PixelMapping(const PixelMapping&)=delete;
  ~PixelMapping() {
    if (locked) --data->mappings[face*data->image->levels+level];
  }
  HRESULT begin(D3DLOCKED_RECT *out, const RECT *rect, DWORD flags) {
    if (!out || locked)
      return D3DERR_INVALIDCALL;
    data->download(face, level);
    int x = rect ? rect->left : 0, y = rect ? rect->top : 0;
    if (x < 0 || y < 0 || uint32_t(x) >= data->width(level) ||
        uint32_t(y) >= data->height(level))
      return D3DERR_INVALIDCALL;
    if (rect && (rect->right > LONG(data->width(level)) ||
                 rect->bottom > LONG(data->height(level)) || rect->right <= x ||
                 rect->bottom <= y))
      return D3DERR_INVALIDCALL;
    locked = true;
    ++data->mappings[face*data->image->levels+level];
    writeLock = !(flags & D3DLOCK_READONLY);
    out->Pitch = data->pitch(level);
    size_t offset =
        compressed(data->format)
            ? size_t(y / 4) * out->Pitch +
                  (x / 4) * (data->format == D3DFMT_DXT1 ? 8 : 16)
            : size_t(y) * out->Pitch + x * d3dFormatBytesPerPixel(data->format);
    out->pBits =
        data->raw.at(face * data->image->levels + level).data() + offset;
    return D3D_OK;
  }
  HRESULT finish() {
    if (!locked)
      return D3DERR_INVALIDCALL;
    locked = false;
    --data->mappings[face*data->image->levels+level];
    if (writeLock)
      data->upload(face, level);
    writeLock = false;
    return D3D_OK;
  }
};
class Surface : public Ref<SurfaceHandle> {
public:
  const std::shared_ptr<SurfaceStorage> storage;
  const std::shared_ptr<TextureData>& data;
  const uint32_t face,level;
  PixelMapping mapping;
  TextureHandle* container=nullptr;
  explicit Surface(std::shared_ptr<SurfaceStorage> s)
      : storage(std::move(s)),data(storage->data),face(storage->face),level(storage->level),mapping(data,face,level) {
    if (storage->textureChild) container=acquireTexture(data);
    storage->wrapper=this;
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
    storage->wrapper=nullptr;
    if (container)
      container->release();
  }
  HRESULT GetDesc(D3DSURFACE_DESC *d) override {
    return data->desc(level, d);
  }
  TextureHandle* acquireParent() override {
    if (container) container->retain();
    return container;
  }

};
static HRESULT outputSurface(const std::shared_ptr<SurfaceStorage>& storage,SurfaceHandle** out) {
  if (!out) return E_POINTER;
  if (!storage) { *out=nullptr; return D3D_OK; }
  std::lock_guard<std::recursive_mutex> lock(storage->data->surfaceMutex);
  if (storage->wrapper) {
    storage->wrapper->retain();
    *out=storage->wrapper;
  } else {
    *out=new Surface(storage);
  }
  return D3D_OK;
}
template <class Interface> class Texture : public Ref<Interface> {

public:
  std::shared_ptr<TextureData> data;
  explicit Texture(std::shared_ptr<TextureData> d) : data(std::move(d)) {
    data->wrapper=this;
  }
  ULONG releaseOwner() override {
    auto owner=data;
    std::lock_guard<std::recursive_mutex> lock(owner->surfaceMutex);
    auto remaining=BindingOwner::releaseOwner();
    if (!remaining) owner->wrapper=nullptr;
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
    return data->filter;
  }
  void GenerateMipSubLevels();
  HRESULT GetLevelDesc(UINT level,
                                         D3DSURFACE_DESC *d) override {
    return data->desc(level, d);
  }
  HRESULT surface(uint32_t face, uint32_t level, SurfaceHandle **out) override {
    if (!out || face >= data->image->faces || level >= data->image->levels)
      return D3DERR_INVALIDCALL;
    std::lock_guard<std::recursive_mutex> lock(data->surfaceMutex);
    uint32_t id = face * data->image->levels + level;
    auto& cached=data->surfaces[id];
    auto storage=cached.lock();
    if (!storage) {
      storage=std::make_shared<SurfaceStorage>(data,face,level,true);
      cached=storage;
    }
    return outputSurface(storage,out);
  }
  std::map<uint32_t,PixelMapping> mappings;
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
static TextureHandle* acquireTexture(const std::shared_ptr<TextureData>& storage) {
  if (!storage) return nullptr;
  std::lock_guard<std::recursive_mutex> lock(storage->surfaceMutex);
  if (storage->wrapper) {
    storage->wrapper->retain();
    return storage->wrapper;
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
// State and state blocks own storage, independently of any guest interface.
// Only GetStreamSource/GetIndices need a live wrapper. Serialize acquisition
// with its final Release so a concurrent getter cannot revive a dead object.
struct BufferStorage final : BackendGeometry, std::enable_shared_from_this<BufferStorage> {
  const DWORD usage, fvf;
  const D3DFORMAT format;
  const D3DPOOL pool;
  std::mutex interfaceMutex;
  GraphicsObject* wrapper=nullptr;
  BufferStorage(UINT bytes,DWORD u,DWORD f,D3DFORMAT fmt,D3DPOOL p)
      : BackendGeometry(bytes,fmt==D3DFMT_VERTEXDATA ? 0 : fmt==D3DFMT_INDEX32 ? 4 : 2,
                        bool(u&D3DUSAGE_DYNAMIC)), usage(u), fvf(f), format(fmt), pool(p) {}
};
template <class Interface> class BufferObject final : public Ref<Interface> {
  ULONG releaseOwner() override {
    auto owner=storage;
    std::lock_guard<std::mutex> guard(owner->interfaceMutex);
    auto remaining=BindingOwner::releaseOwner();
    if (!remaining) owner->wrapper=nullptr;
    return remaining;
  }
public:
  const std::shared_ptr<BufferStorage> storage;
  explicit BufferObject(std::shared_ptr<BufferStorage> buffer) : storage(std::move(buffer)) {
    storage->wrapper=this;
  }
  BufferObject(UINT bytes,DWORD u,DWORD f,D3DFORMAT fmt,D3DPOOL p)
      : BufferObject(std::make_shared<BufferStorage>(bytes,u,f,fmt,p)) {}
  HRESULT GetDesc(typename Interface::Desc* out) override {
    if (!out) return E_POINTER;
    constexpr bool vertex=std::is_same_v<Interface,VertexBufferHandle>;
    *out = {};
    out->Format = storage->format;
    out->Type = vertex ? D3DRTYPE_VERTEXBUFFER : D3DRTYPE_INDEXBUFFER;
    out->Usage = storage->usage;
    out->Pool = storage->pool;
    out->Size = storage->size;
    if constexpr (vertex) out->FVF = storage->fvf;
    return D3D_OK;
  }
};
using VertexBuffer = BufferObject<VertexBufferHandle>;
using IndexBuffer = BufferObject<IndexBufferHandle>;
static GraphicsObject* acquireBuffer(const std::shared_ptr<BufferStorage>& buffer) {
  if (!buffer) return nullptr;
  std::lock_guard<std::mutex> guard(buffer->interfaceMutex);
  if (buffer->wrapper) {
    buffer->wrapper->retain();
    return buffer->wrapper;
  }
  if (buffer->indexBytes) return new IndexBuffer(buffer);
  return new VertexBuffer(buffer);
}
static Bytes shaderBytes(const DWORD *tokens) {
  if (!tokens)
    throw std::runtime_error("Null shader bytecode");
  size_t words = 1;
  while (words < 65536) {
    DWORD op = tokens[words];
    if (op == 0x0000ffff) {
      ++words;
      return Bytes(reinterpret_cast<const uint8_t *>(tokens),
                   reinterpret_cast<const uint8_t *>(tokens + words));
    }
    if ((op & 0xffff) == 0xfffe)
      words += 1 + ((op >> 16) & 0x7fff);
    else if (((tokens[0] >> 8) & 255) >= 2)
      words += 1 + ((op >> 24) & 15);
    else
      ++words;
  }
  throw std::runtime_error("Unterminated shader bytecode");
}
template<class T> struct PipelineStorage : BackendPipelineResource, std::enable_shared_from_this<T> {
  std::mutex interfaceMutex;
  GraphicsObject* wrapper=nullptr;
  explicit PipelineStorage(StateField field) : BackendPipelineResource{field} {}
};

// A query reuses the live interface or recreates it without decoding the
// declaration or hashing and capturing the original shader a second time.
template<class Interface,class Storage> class PipelineObject : public Ref<Interface> {
  ULONG releaseOwner() override {
    auto owner=storage;
    std::lock_guard<std::mutex> guard(owner->interfaceMutex);
    auto remaining=BindingOwner::releaseOwner();
    if (!remaining) owner->wrapper=nullptr;
    return remaining;
  }
public:
  const std::shared_ptr<Storage> storage;
  explicit PipelineObject(std::shared_ptr<Storage> value) : storage(std::move(value)) {
    storage->wrapper=this;
  }
};
template<class Wrapper,class Storage>
static GraphicsObject* acquirePipeline(const std::shared_ptr<Storage>& value) {
  if (!value) return nullptr;
  std::lock_guard<std::mutex> guard(value->interfaceMutex);
  if (!value->wrapper) return new Wrapper(value);
  value->wrapper->retain();
  return value->wrapper;
}
template<class Wrapper,class Storage,class Interface>
static HRESULT outputPipeline(const std::shared_ptr<Storage>& value,Interface** out) {
  if (!out) return E_POINTER;
  *out=static_cast<Interface*>(acquirePipeline<Wrapper>(value));
  return D3D_OK;
}

struct ShaderStorage final : PipelineStorage<ShaderStorage> {
  const Bytes bytecode;
  const bool vertex;
  const uint64_t codeHash;
#ifndef FO2_NATIVE_ONLY
  std::map<uint64_t, std::shared_ptr<Shader>> variants;
#endif
  ShaderStorage(const DWORD *tokens, bool v) : ShaderStorage(shaderBytes(tokens),v) {}
  ShaderStorage(Bytes bytes, bool v)
      : PipelineStorage(v ? StateField::VertexProgram : StateField::PixelProgram),
        bytecode(std::move(bytes)), vertex(v),codeHash(shaderHash(bytecode.data(),bytecode.size())) {
    captureShader(bytecode.data(), bytecode.size());
  }
#ifndef FO2_NATIVE_ONLY
  std::shared_ptr<Shader> translated(uint32_t colors, uint32_t cubes,
                                     bool fog = false) {
    if (vertex)
      cubes = 0;
    else
      colors = 0;
    uint64_t key = colors | (uint64_t(cubes) << 32) | (uint64_t(fog) << 48);
    auto &result = variants[key];
    if (!result)
      result = translateShader(bytecode, vertex, colors, cubes, fog);
    return result;
  }
#endif
};
template <class Interface> class ShaderObject final : public PipelineObject<Interface,ShaderStorage> {
  using Base=PipelineObject<Interface,ShaderStorage>;
public:
  using Base::Base;
  ShaderObject(const DWORD* tokens,bool vertex) : Base(std::make_shared<ShaderStorage>(tokens,vertex)) {}
  HRESULT GetFunction(void *out, UINT *size) override {
    const auto& bytecode=this->storage->bytecode;
    if (!size)
      return E_POINTER;
    if (!out) {
      *size = bytecode.size();
      return D3D_OK;
    }
    if (*size < bytecode.size())
      return D3DERR_INVALIDCALL;
    std::memcpy(out, bytecode.data(), bytecode.size());
    *size = bytecode.size();
    return D3D_OK;
  }
};
using VertexShader = ShaderObject<VertexShaderHandle>;
using PixelShader = ShaderObject<PixelShaderHandle>;
static std::vector<D3DVERTEXELEMENT9> fvfElements(DWORD);
static_assert(unsigned(VertexSemantic::Position)==D3DDECLUSAGE_POSITION &&
              unsigned(VertexSemantic::ScreenPosition)==D3DDECLUSAGE_POSITIONT &&
              unsigned(VertexSemantic::Color)==D3DDECLUSAGE_COLOR &&
              unsigned(VertexSemantic::Normal)==D3DDECLUSAGE_NORMAL &&
              unsigned(VertexSemantic::TexCoord)==D3DDECLUSAGE_TEXCOORD);

static VertexLayout nativeLayout(const std::vector<D3DVERTEXELEMENT9>& elements) {
  VertexLayout layout;
  layout.fields.reserve(elements.size());
  for (const auto& e:elements) {
    if (e.Stream==0xff) break;
    const bool supported=!e.Method && e.Type!=D3DDECLTYPE_UDEC3 &&
        e.Type!=D3DDECLTYPE_DEC3N && e.Type<=D3DDECLTYPE_FLOAT16_4;
    const auto type=supported ? static_cast<Element>(e.Type>=D3DDECLTYPE_FLOAT16_2 ? e.Type-2 : e.Type)
                              : Element::Float1;
    layout.fields.push_back({e.Stream,e.Offset,type,static_cast<VertexSemantic>(e.Usage),e.UsageIndex,supported});
  }
  return layout;
}

struct DeclarationStorage final : PipelineStorage<DeclarationStorage> {
  std::vector<D3DVERTEXELEMENT9> elements;
  VertexLayout layout;
  explicit DeclarationStorage(const D3DVERTEXELEMENT9 *p) : PipelineStorage(StateField::Declaration) {
    if (!p)
      throw std::runtime_error("Null declaration");
    for (unsigned i = 0; i < 65; ++i) {
      elements.push_back(p[i]);
      if (p[i].Stream == 0xff) {
        layout=nativeLayout(elements);
        return;
      }
    }
    throw std::runtime_error("Unterminated declaration");
  }
};
class Declaration final : public PipelineObject<DeclarationHandle,DeclarationStorage> {
public:
  using PipelineObject::PipelineObject;
  explicit Declaration(const D3DVERTEXELEMENT9* p) : PipelineObject(std::make_shared<DeclarationStorage>(p)) {}
  HRESULT GetDeclaration(D3DVERTEXELEMENT9 *out,
                                           UINT *count) override {
    const auto& elements=storage->elements;
    if (!count)
      return E_POINTER;
    if (out && *count < elements.size())
      return D3DERR_INVALIDCALL;
    if (out)
      std::memcpy(out, elements.data(), elements.size() * sizeof(*out));
    *count = elements.size();
    return D3D_OK;
  }
};
struct State : DrawState, fo2guest::ShaderRegisters {
  MaterialState properties;
  const MaterialState& materials() const { return properties; }
  void vertexSlot(std::shared_ptr<ShaderStorage> owner) {
    auto* program=owner.get();
    vertexProgram=program ? ProgramId{program->codeHash,program->bytecode.size()} : ProgramId{};
    vs=std::move(owner);
  }
  void pixelSlot(std::shared_ptr<ShaderStorage> owner) {
    auto* program=owner.get();
    pixelProgram=program ? ProgramId{program->codeHash,program->bytecode.size()} : ProgramId{};
    ps=std::move(owner);
  }
  void textureSlot(unsigned slot,std::shared_ptr<TextureData> data);
  void streamSlot(unsigned slot,std::shared_ptr<BufferStorage> owner,UINT offset,UINT stride);
  void indexSlot(std::shared_ptr<BufferStorage> owner);
  void surfaceSlot(bool isDepth,std::shared_ptr<SurfaceStorage> owner);
  void streamRate(unsigned slot,UINT frequency);
  void renderValue(uint32_t key,DWORD value);
  void samplerValue(uint32_t slot,uint32_t key,DWORD value);
  std::array<DWORD, 256> rs{};
  std::array<std::array<DWORD, 16>, 16> ss{};
  std::array<std::array<DWORD, 33>, 8> tss{};
  std::array<std::shared_ptr<TextureData>, 16> textures;
  std::array<std::shared_ptr<BufferStorage>, 16> streams;
  std::array<UINT, 16> frequencies{};
  std::shared_ptr<BufferStorage> indices;
  std::shared_ptr<ShaderStorage> vs;
  std::shared_ptr<ShaderStorage> ps;
  std::shared_ptr<DeclarationStorage> declaration;
  std::shared_ptr<SurfaceStorage> target, depth;
  DWORD fvf = 0;
  std::map<uint32_t,TransformMatrix> transforms;
  SurfaceMaterial material{};
};
struct Mask {
  std::bitset<256> rs, vf, pf;
  std::array<std::bitset<16>, 16> ss;
  std::array<std::bitset<33>, 8> tss;
  std::bitset<16> textures, streams, frequencies, vi, pi, vb, pb;
  bool vs = false, ps = false, decl = false, fvf = false, viewport = false,
       scissor = false, indices = false, material = false;
  std::set<uint32_t> transforms;
};
static std::shared_ptr<Image> surfaceImage(SurfaceHandle *);
class Device;
struct RecordedState : StateSnapshot {
  Device* device;
  // Compile the selection once on capture. Only selected bindings stay alive.
  std::vector<std::function<void(State&,bool)>> edits;
  explicit RecordedState(Device*);
  ~RecordedState();
  void initialize(const State&,Mask);
  HRESULT capture();
  HRESULT apply();
};
class StateBlock : public Ref<BlockHandle> {
public:
  RecordedState snapshot;
  explicit StateBlock(Device* d) : snapshot(d) {}
  HRESULT Capture() override { return snapshot.capture(); }
  HRESULT Apply() override { return snapshot.apply(); }
};
class Adapter;
struct RenderContext : CommandContext {
  std::shared_ptr<Renderer> renderer;
  State state,recordState;
  Mask recordMask;
  bool recording=false;
  explicit RenderContext(std::shared_ptr<Renderer> owner) : renderer(std::move(owner)) {}
  State &target() { return recording ? recordState : state; }
  HRESULT beginRecording() {
    if (recording)
      return D3DERR_INVALIDCALL;
    recording = true;
    recordState = state;
    recordMask = {};
    return D3D_OK;
  }
  Mask allMask(StateScope);
  HRESULT apply(const StateUpdate&);
  HRESULT multiplyValue(uint32_t,const TransformMatrix&);
  HRESULT textureStage(uint32_t s,uint32_t t,uint32_t v) {
    if (s >= 8 || t >= 33)
      return D3DERR_INVALIDCALL;
    target().tss[s][t] = v;
    if (recording)
      recordMask.tss[s][t] = true;
    return D3D_OK;
  }
  HRESULT declarationValue(DeclarationStorage* declaration) {
    target().layout=declaration ? declaration->layout : VertexLayout{};
    target().declaration=declaration ? declaration->shared_from_this() : nullptr;
    target().fvf = 0;
    if (recording) {
      recordMask.decl = true;
      recordMask.fvf = true;
    }
    return D3D_OK;
  }
  HRESULT fvfValue(DWORD f) {
    // Unsupported FVF values retain the compatibility path's draw-time error.
    const auto pos=f&D3DFVF_POSITION_MASK;
    target().layout=(pos==D3DFVF_XYZ || pos==D3DFVF_XYZRHW) &&
        ((f&D3DFVF_TEXCOUNT_MASK)>>D3DFVF_TEXCOUNT_SHIFT)<=8 ? nativeLayout(fvfElements(f)) : VertexLayout{};
    target().fvf = f;
    target().declaration.reset();
    if (recording) {
      recordMask.decl = true;
      recordMask.fvf = true;
    }
    return D3D_OK;
  }
  HRESULT viewportValue(const Viewport& value) {
    target().viewport=value;
    if (recording)
      recordMask.viewport = true;
    return D3D_OK;
  }
  HRESULT scissorValue(const Scissor& value) {
    target().scissor=value;
    if (recording)
      recordMask.scissor = true;
    return D3D_OK;
  }
  HRESULT transformValue(uint32_t t,const TransformMatrix& value) {
    target().transforms[t]=value;
    if (recording)
      recordMask.transforms.insert(t);
    return D3D_OK;
  }
  HRESULT materialValue(const SurfaceMaterial& value) {
    target().material=value;
    if (recording)
      recordMask.material = true;
    return D3D_OK;
  }
};
class Device : public Ref<DeviceHandle>, public RenderContext {
public:
  Adapter *adapter;
  D3DPRESENT_PARAMETERS parameters{};
  std::shared_ptr<SurfaceStorage> back, initialDepth;
  Device(Adapter *, D3DPRESENT_PARAMETERS, std::shared_ptr<Renderer>);
  ~Device();
  HRESULT reset(D3DPRESENT_PARAMETERS *p);
#ifndef FO2_NATIVE_ONLY
  Draw prepare();
  HRESULT draw(const DrawRange&);
  HRESULT drawInline(const DrawRange&,const void* vertices,const void* indices);
#endif
  HRESULT presentFrame();
  HRESULT clearRegion(const ClearRegion&,const Scissor*);


  UINT GetAvailableTextureMem() override {
    return 512u << 20;
  }
  HRESULT GetDirect3D(AdapterHandle **) override;
  HRESULT GetDeviceCaps(D3DCAPS9 *) override;
  HRESULT GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS *p) override {
    if (!p)
      return E_POINTER;
    *p = {};
    p->DeviceType = D3DDEVTYPE_HAL;
    p->hFocusWindow = reinterpret_cast<HWND>(hostWindow);
    p->BehaviorFlags = D3DCREATE_HARDWARE_VERTEXPROCESSING;
    return D3D_OK;
  }
  HRESULT Reset(D3DPRESENT_PARAMETERS *p) override {
    return reset(p);
  }
  HRESULT GetBackBuffer(UINT, UINT, D3DBACKBUFFER_TYPE,
                                          SurfaceHandle **p) override {
    return outputSurface(back, p);
  }
  HRESULT Clear(DWORD, const D3DRECT *, DWORD, D3DCOLOR,
                                  float, DWORD);
  HRESULT CreateTexture(UINT, UINT, UINT, DWORD, D3DFORMAT,
                                          D3DPOOL, ImageHandle **,
                                          HANDLE *);
  HRESULT CreateCubeTexture(UINT, UINT, DWORD, D3DFORMAT,
                                              D3DPOOL, CubeHandle **,
                                              HANDLE *);
  HRESULT CreateVertexBuffer(UINT, DWORD, DWORD, D3DPOOL,
                                               VertexBufferHandle **,
                                               HANDLE *);
  HRESULT CreateIndexBuffer(UINT, DWORD, D3DFORMAT, D3DPOOL,
                                              IndexBufferHandle **,
                                              HANDLE *);
  HRESULT CreateRenderTarget(UINT, UINT, D3DFORMAT,
                                               D3DMULTISAMPLE_TYPE, DWORD,
                                               WINBOOL, SurfaceHandle **,
                                               HANDLE *) override;
  HRESULT CreateDepthStencilSurface(UINT, UINT, D3DFORMAT,
                                                      D3DMULTISAMPLE_TYPE,
                                                      DWORD, WINBOOL,
                                                      SurfaceHandle **,
                                                      HANDLE *) override;
  HRESULT CreateOffscreenPlainSurface(UINT, UINT, D3DFORMAT,
                                                        D3DPOOL,
                                                        SurfaceHandle **,
                                                        HANDLE *) override;
  HRESULT UpdateSurface(SurfaceHandle *, const RECT *,
                                          SurfaceHandle *,
                                          const POINT *);
  HRESULT UpdateTexture(TextureHandle *,
                                          TextureHandle *);
  HRESULT GetRenderTargetData(SurfaceHandle *,
                                                SurfaceHandle *) override;
  HRESULT StretchRect(SurfaceHandle *, const RECT *,
                                        SurfaceHandle *, const RECT *,
                                        D3DTEXTUREFILTERTYPE);
  HRESULT GetRenderTarget(DWORD i,
                                            SurfaceHandle **p) override {
    return i ? D3DERR_INVALIDCALL : outputSurface(state.target, p);
  }
  HRESULT GetDepthStencilSurface(SurfaceHandle **p) override {
    return outputSurface(state.depth, p);
  }
  HRESULT GetSamplerState(DWORD s, D3DSAMPLERSTATETYPE t,
                                            DWORD *p) {
    if (!p || s >= 16 || t >= 16)
      return D3DERR_INVALIDCALL;
    *p = state.ss[s][t];
    return D3D_OK;
  }
  HRESULT GetVertexShader(VertexShaderHandle **p) {
    return outputPipeline<VertexShader>(state.vs, p);
  }
  HRESULT GetFVF(DWORD *p) {
    if (!p)
      return E_POINTER;
    *p = state.fvf;
    return D3D_OK;
  }
  HRESULT GetIndices(IndexBufferHandle **p) {
    if (!p) return E_POINTER;
    *p=static_cast<IndexBufferHandle*>(acquireBuffer(state.indices));
    return D3D_OK;
  }
  HRESULT GetStreamSource(UINT n, VertexBufferHandle **p,
                                            UINT *offset,
                                            UINT *stride) {
    if (n >= 16 || !offset || !stride)
      return D3DERR_INVALIDCALL;
    *offset = state.offsets[n];
    *stride = state.strides[n];
    if (!p) return E_POINTER;
    *p=static_cast<VertexBufferHandle*>(acquireBuffer(state.streams[n]));
    return D3D_OK;
  }
  HRESULT GetScissorRect(RECT *p) {
    if (!p)
      return E_POINTER;
    const auto& s=state.scissor;
    *p = {s.left,s.top,s.right,s.bottom};
    return D3D_OK;
  }
  HRESULT CreateVertexShader(const DWORD *p, VertexShaderHandle **out) {
    return backendCreateVertexShader(p,out);
  }
  HRESULT CreatePixelShader(const DWORD *p, PixelShaderHandle **out) {
    return backendCreatePixelShader(p,out);
  }
  HRESULT CreateVertexDeclaration(
      const D3DVERTEXELEMENT9 *p, DeclarationHandle **out) {
    return backendCreateDeclaration(p,out);
  }
  HRESULT BeginStateBlock() { return beginRecording(); }
  HRESULT EndStateBlock(BlockHandle **out);
  HRESULT CreateStateBlock(D3DSTATEBLOCKTYPE,
                                             BlockHandle **);
#ifndef FO2_NATIVE_ONLY
  HRESULT DrawPrimitiveUP(D3DPRIMITIVETYPE, UINT,
                                            const void *, UINT);
#endif
  HRESULT ValidateDevice(DWORD *p) override {
    if (p)
      *p = 1;
    return D3D_OK;
  }
};
class Adapter : public Ref<AdapterHandle> {
public:
  UINT GetAdapterCount() override { return 1; }
  HRESULT GetAdapterIdentifier(UINT, DWORD, D3DADAPTER_IDENTIFIER9 *p) override {
    if (!p)
      return E_POINTER;
    *p = {};
    std::strcpy(p->Driver, "Metal");
    std::strcpy(p->Description, "Apple Metal native renderer");
    std::strcpy(p->DeviceName, "Display");
    p->VendorId = 0x106b;
    p->WHQLLevel = 1;
    return D3D_OK;
  }
  UINT GetAdapterModeCount(UINT, D3DFORMAT) override {
    return 1;
  }
  HRESULT EnumAdapterModes(UINT, D3DFORMAT f, UINT n,
                                             D3DDISPLAYMODE *p) override {
    if (n || !p)
      return D3DERR_INVALIDCALL;
    *p = {renderWidth, renderHeight, 60, f};
    return D3D_OK;
  }
  HRESULT GetAdapterDisplayMode(UINT,
                                                  D3DDISPLAYMODE *p) override {
    return EnumAdapterModes(0, D3DFMT_X8R8G8B8, 0, p);
  }
  HRESULT CheckDeviceType(UINT, D3DDEVTYPE, D3DFORMAT,
                                            D3DFORMAT, WINBOOL) override {
    return D3D_OK;
  }
  HRESULT CheckDeviceFormat(UINT, D3DDEVTYPE, D3DFORMAT,
                                              DWORD, D3DRESOURCETYPE type,
                                              D3DFORMAT f) override {
    if (type == D3DRTYPE_VOLUMETEXTURE)
      return D3DERR_NOTAVAILABLE;
    switch (f) {
    case D3DFMT_A8R8G8B8:
    case D3DFMT_X8R8G8B8:
    case D3DFMT_A8B8G8R8:
    case D3DFMT_R5G6B5:
    case D3DFMT_A1R5G5B5:
    case D3DFMT_X1R5G5B5:
    case D3DFMT_A4R4G4B4:
    case D3DFMT_A8:
    case D3DFMT_L8:
    case D3DFMT_A8L8:
    case D3DFMT_DXT1:
    case D3DFMT_DXT3:
    case D3DFMT_DXT5:
    case D3DFMT_D16:
    case D3DFMT_D24X8:
    case D3DFMT_D24S8:
    case D3DFMT_D32:
      return D3D_OK;
    default:
      return D3DERR_NOTAVAILABLE;
    }
  }
  HRESULT CheckDeviceMultiSampleType(UINT, D3DDEVTYPE, D3DFORMAT, WINBOOL,
                             D3DMULTISAMPLE_TYPE t, DWORD *quality) override {
    if (quality)
      *quality = t == D3DMULTISAMPLE_NONE ? 1 : 0;
    return t == D3DMULTISAMPLE_NONE ? D3D_OK : D3DERR_NOTAVAILABLE;
  }
  HRESULT CheckDepthStencilMatch(UINT, D3DDEVTYPE, D3DFORMAT,
                                                   D3DFORMAT,
                                                   D3DFORMAT) override {
    return D3D_OK;
  }
  HRESULT CheckDeviceFormatConversion(UINT, D3DDEVTYPE,
                                                        D3DFORMAT,
                                                        D3DFORMAT) override {
    return D3D_OK;
  }
  HMONITOR GetAdapterMonitor(UINT) override {
    return nullptr;
  }
  HRESULT GetDeviceCaps(UINT, D3DDEVTYPE,
                                          D3DCAPS9 *) override;
};
HRESULT Adapter::GetDeviceCaps(UINT Adapter, D3DDEVTYPE DeviceType,
                               D3DCAPS9 *pCaps) {
  if (!pCaps)
    return D3DERR_INVALIDCALL;
  std::memset(pCaps, 0, sizeof(*pCaps));
  pCaps->DeviceType = DeviceType;
  pCaps->AdapterOrdinal = Adapter;
  pCaps->Caps2 = D3DCAPS2_CANRENDERWINDOWED | D3DCAPS2_FULLSCREENGAMMA;
  pCaps->PresentationIntervals =
      D3DPRESENT_INTERVAL_IMMEDIATE | D3DPRESENT_INTERVAL_ONE;
  pCaps->DevCaps =
      D3DDEVCAPS_EXECUTESYSTEMMEMORY | D3DDEVCAPS_EXECUTEVIDEOMEMORY |
      D3DDEVCAPS_TLVERTEXSYSTEMMEMORY | D3DDEVCAPS_TLVERTEXVIDEOMEMORY |
      D3DDEVCAPS_HWTRANSFORMANDLIGHT | D3DDEVCAPS_CANRENDERAFTERFLIP;
  pCaps->PrimitiveMiscCaps =
      D3DPMISCCAPS_CULLNONE | D3DPMISCCAPS_CULLCW | D3DPMISCCAPS_CULLCCW |
      D3DPMISCCAPS_COLORWRITEENABLE | D3DPMISCCAPS_BLENDOP;
  pCaps->RasterCaps = D3DPRASTERCAPS_ZTEST | D3DPRASTERCAPS_FOGVERTEX |
                      D3DPRASTERCAPS_FOGTABLE | D3DPRASTERCAPS_MIPMAPLODBIAS |
                      D3DPRASTERCAPS_SCISSORTEST | D3DPRASTERCAPS_DEPTHBIAS |
                      D3DPRASTERCAPS_SLOPESCALEDEPTHBIAS;
  pCaps->ZCmpCaps = 0xFF;
  pCaps->SrcBlendCaps = 0x1FFF;
  pCaps->DestBlendCaps = 0x1FFF;
  pCaps->AlphaCmpCaps = 0xFF;
  pCaps->ShadeCaps = D3DPSHADECAPS_COLORGOURAUDRGB |
                     D3DPSHADECAPS_SPECULARGOURAUDRGB |
                     D3DPSHADECAPS_ALPHAGOURAUDBLEND | D3DPSHADECAPS_FOGGOURAUD;
  pCaps->TextureCaps = D3DPTEXTURECAPS_PERSPECTIVE | D3DPTEXTURECAPS_POW2 |
                       D3DPTEXTURECAPS_NONPOW2CONDITIONAL |
                       D3DPTEXTURECAPS_ALPHA | D3DPTEXTURECAPS_CUBEMAP |
                       D3DPTEXTURECAPS_MIPMAP | D3DPTEXTURECAPS_MIPCUBEMAP |
                       D3DPTEXTURECAPS_PROJECTED;
  pCaps->CubeTextureFilterCaps = pCaps->TextureFilterCaps =
      D3DPTFILTERCAPS_MINFPOINT | D3DPTFILTERCAPS_MINFLINEAR |
      D3DPTFILTERCAPS_MAGFPOINT | D3DPTFILTERCAPS_MAGFLINEAR |
      D3DPTFILTERCAPS_MIPFPOINT | D3DPTFILTERCAPS_MIPFLINEAR |
      D3DPTFILTERCAPS_MINFANISOTROPIC | D3DPTFILTERCAPS_MAGFANISOTROPIC;
  pCaps->TextureAddressCaps = D3DPTADDRESSCAPS_WRAP | D3DPTADDRESSCAPS_MIRROR |
                              D3DPTADDRESSCAPS_CLAMP |
                              D3DPTADDRESSCAPS_INDEPENDENTUV;
  pCaps->MaxTextureWidth = 2048;
  pCaps->MaxTextureHeight = 2048;
  pCaps->MaxVolumeExtent = 0;
  pCaps->MaxTextureRepeat = 8192;
  pCaps->MaxTextureAspectRatio = 2048;
  // Same as DXVK/Windows drivers. NFSU2 derives its world-texture filtering
  // from this value: with MaxAnisotropy = 1 it explicitly selects POINT min/mag
  // filtering (blocky roads).
  pCaps->MaxAnisotropy = 16;
  pCaps->MaxVertexW = 1e10f;
  pCaps->GuardBandLeft = -8192.0f;
  pCaps->GuardBandTop = -8192.0f;
  pCaps->GuardBandRight = 8192.0f;
  pCaps->GuardBandBottom = 8192.0f;
  pCaps->StencilCaps = 0xFF | D3DSTENCILCAPS_TWOSIDED;
  pCaps->FVFCaps = 8;
  pCaps->TextureOpCaps = 0x03FFFFFF & ~(D3DTEXOPCAPS_BUMPENVMAP |
                                        D3DTEXOPCAPS_BUMPENVMAPLUMINANCE);
  pCaps->MaxTextureBlendStages = 8;
  pCaps->MaxSimultaneousTextures = 8;
  pCaps->VertexProcessingCaps = D3DVTXPCAPS_TEXGEN |
                                D3DVTXPCAPS_DIRECTIONALLIGHTS |
                                D3DVTXPCAPS_LOCALVIEWER;
  pCaps->MaxActiveLights = 8;
  pCaps->MaxUserClipPlanes = 0;
  pCaps->MaxVertexBlendMatrices = 0;
  pCaps->MaxPrimitiveCount = 0xFFFFF;
  pCaps->MaxVertexIndex = 0xFFFFFF;
  pCaps->MaxStreams = 16;
  pCaps->MaxStreamStride = 256;
  pCaps->VertexShaderVersion = 0xfffe0300u;
  pCaps->MaxVertexShaderConst = 256;
  pCaps->PixelShaderVersion = 0xffff0300u;
  pCaps->PixelShader1xMaxValue = 8.0f;
  pCaps->DeclTypes = D3DDTCAPS_UBYTE4 | D3DDTCAPS_UBYTE4N | D3DDTCAPS_SHORT2N |
                     D3DDTCAPS_SHORT4N | D3DDTCAPS_USHORT2N |
                     D3DDTCAPS_USHORT4N;
  pCaps->NumSimultaneousRTs = 1;
  pCaps->MaxPointSize = 64.0f;
  return D3D_OK;
}

Device::Device(Adapter *a, D3DPRESENT_PARAMETERS p, std::shared_ptr<Renderer> owner)
    : RenderContext(std::move(owner)), adapter(a) {
  reset(&p);
  adapter->retain();
  currentDevice = this;
}
Device::~Device() {
  renderer->wait();
  currentDevice = nullptr;
  adapter->release();
}
HRESULT Device::GetDirect3D(AdapterHandle **out) {
  if (!out)
    return E_POINTER;
  *out = adapter;
  adapter->retain();
  return D3D_OK;
}
HRESULT Device::GetDeviceCaps(D3DCAPS9 *p) {
  return adapter->GetDeviceCaps(0, D3DDEVTYPE_HAL, p);
}
static std::shared_ptr<TextureData> textureData(TextureHandle *p) {
  if (auto t = dynamic_cast<Texture2D *>(p))
    return t->data;
  if (auto t = dynamic_cast<TextureCube *>(p))
    return t->data;
  return {};
}
static std::shared_ptr<Image> surfaceImage(SurfaceHandle *p) {
  auto s = dynamic_cast<Surface *>(p);
  if (!s)
    return {};
  return s->storage->view;
}
void State::textureSlot(unsigned slot,std::shared_ptr<TextureData> data) {
  sampled[slot]=data ? Texture{data->image,bool(data->usage&D3DUSAGE_RENDERTARGET),
                               bool(data->usage&D3DUSAGE_DEPTHSTENCIL)} : Texture{};
  sampled[slot].unresolved=data && !sampled[slot].image;
  textures[slot]=std::move(data);
}
void State::streamSlot(unsigned slot,std::shared_ptr<BufferStorage> owner,UINT offset,UINT stride) {
  auto* vb=owner.get();
  vertices[slot]=vb ? Stream{vb->data,vb->dynamic} : Stream{};
  offsets[slot]=offset;
  strides[slot]=stride;
  streams[slot]=std::move(owner);
}
void State::streamRate(unsigned slot,UINT frequency) {
  frequencies[slot]=frequency;
  const auto count=frequency&0x3fffffffu;
  rates[slot]={frequency&D3DSTREAMSOURCE_INDEXEDDATA ? count : 0,
               frequency&D3DSTREAMSOURCE_INSTANCEDATA ? count : 0,frequency>1};
}
void State::indexSlot(std::shared_ptr<BufferStorage> owner) {
  auto* ib=owner.get();
  indexBuffer=ib ? ib->data : nullptr;
  indexBytes=ib ? ib->indexBytes : 0;
  indices=std::move(owner);
}
void State::surfaceSlot(bool isDepth,std::shared_ptr<SurfaceStorage> owner) {
  (isDepth ? depthTarget : colorTarget)=owner ? owner->view : nullptr;
  (isDepth ? depth : target)=std::move(owner);
}
HRESULT Device::reset(D3DPRESENT_PARAMETERS *p) {
  if (!p)
    return E_POINTER;
  renderer->wait();
  parameters = *p;
  if (!parameters.BackBufferWidth)
    parameters.BackBufferWidth = renderWidth;
  if (!parameters.BackBufferHeight)
    parameters.BackBufferHeight = renderHeight;
  state = {};
  auto w = parameters.BackBufferWidth, h = parameters.BackBufferHeight;
  back = std::make_shared<SurfaceStorage>(std::make_shared<TextureData>(
      w, h, 1, 1,
      parameters.BackBufferFormat == D3DFMT_UNKNOWN
          ? D3DFMT_A8R8G8B8
          : parameters.BackBufferFormat,
      D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, renderer));
  state.surfaceSlot(false,back);
  if (parameters.EnableAutoDepthStencil)
    initialDepth =
        std::make_shared<SurfaceStorage>(std::make_shared<TextureData>(
            w, h, 1, 1, parameters.AutoDepthStencilFormat,
            D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT, renderer));
  else
    initialDepth.reset();
  state.surfaceSlot(true,initialDepth);
  state.viewport = {0, 0, w, h, 0, 1};
  state.scissor = {0, 0, LONG(w), LONG(h)};
  auto &r = state.rs;
  r[D3DRS_TEXTUREFACTOR] = 0xffffffff;
  r[D3DRS_BLENDFACTOR] = 0xffffffff;
  r[D3DRS_FOGEND] = 0x3f800000;
  r[D3DRS_FOGDENSITY] = 0x3f800000;
  r[D3DRS_ZENABLE] = parameters.EnableAutoDepthStencil;
  r[D3DRS_ZWRITEENABLE] = 1;
  r[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
  r[D3DRS_CULLMODE] = D3DCULL_CCW;
  r[D3DRS_FILLMODE] = D3DFILL_SOLID;
  r[D3DRS_SRCBLEND] = D3DBLEND_ONE;
  r[D3DRS_DESTBLEND] = D3DBLEND_ZERO;
  r[D3DRS_SRCBLENDALPHA] = D3DBLEND_ONE;
  r[D3DRS_DESTBLENDALPHA] = D3DBLEND_ZERO;
  r[D3DRS_BLENDOP] = r[D3DRS_BLENDOPALPHA] = D3DBLENDOP_ADD;
  r[D3DRS_COLORWRITEENABLE] = 15;
  r[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
  r[D3DRS_STENCILFUNC] = D3DCMP_ALWAYS;
  r[D3DRS_STENCILFAIL] = r[D3DRS_STENCILZFAIL] = r[D3DRS_STENCILPASS] =
      D3DSTENCILOP_KEEP;
  r[D3DRS_CCW_STENCILFUNC] = D3DCMP_ALWAYS;
  r[D3DRS_CCW_STENCILFAIL] = r[D3DRS_CCW_STENCILZFAIL] =
      r[D3DRS_CCW_STENCILPASS] = D3DSTENCILOP_KEEP;
  r[D3DRS_STENCILMASK] = r[D3DRS_STENCILWRITEMASK] = ~0u;
  for (auto &s : state.ss) {
    s[D3DSAMP_ADDRESSU] = s[D3DSAMP_ADDRESSV] = s[D3DSAMP_ADDRESSW] =
        D3DTADDRESS_WRAP;
    s[D3DSAMP_MINFILTER] = s[D3DSAMP_MAGFILTER] = D3DTEXF_POINT;
    s[D3DSAMP_MAXANISOTROPY] = 1;
  }
  for (unsigned i = 0; i < 8; ++i) {
    state.tss[i][D3DTSS_TEXCOORDINDEX] = i;
    state.tss[i][D3DTSS_RESULTARG] = D3DTA_CURRENT;
    state.tss[i][D3DTSS_COLORARG0] = state.tss[i][D3DTSS_ALPHAARG0] =
        D3DTA_CURRENT;
    state.tss[i][D3DTSS_COLOROP] = i ? D3DTOP_DISABLE : D3DTOP_MODULATE;
    state.tss[i][D3DTSS_COLORARG1] = D3DTA_TEXTURE;
    state.tss[i][D3DTSS_COLORARG2] = D3DTA_CURRENT;
    state.tss[i][D3DTSS_ALPHAOP] = i ? D3DTOP_DISABLE : D3DTOP_SELECTARG1;
    state.tss[i][D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
    state.tss[i][D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
  }
  for (auto key : {D3DTS_WORLD, D3DTS_VIEW, D3DTS_PROJECTION}) {
    TransformMatrix m{};
    for (unsigned i = 0; i < 4; ++i)
      m.m[i][i] = 1;
    state.transforms[key] = m;
  }
  for (unsigned i=0;i<state.rs.size();++i) state.renderValue(i,state.rs[i]);
  for (unsigned i=0;i<state.ss.size();++i)
    for (unsigned j=0;j<state.ss[i].size();++j) state.samplerValue(i,j,state.ss[i][j]);
  renderer->resize(w, h);
  return D3D_OK;
}
HRESULT Device::CreateTexture(UINT w, UINT h, UINT l, DWORD u, D3DFORMAT f,
                              D3DPOOL p, ImageHandle **out, HANDLE *) {
  return backendCreateTexture(this,w,h,l,u,f,p,out);
}
HRESULT Device::CreateCubeTexture(UINT w, UINT l, DWORD u, D3DFORMAT f,
                                  D3DPOOL p, CubeHandle **out,
                                  HANDLE *) {
  return backendCreateCubeTexture(this,w,l,u,f,p,out);
}
HRESULT Device::CreateVertexBuffer(UINT n, DWORD u, DWORD f, D3DPOOL p,
                                   VertexBufferHandle **out, HANDLE *) {
  if (!out)
    return E_POINTER;
  *out = static_cast<VertexBufferHandle*>(backendCreateGeometry(false,n,u,f,p));
  return D3D_OK;
}
HRESULT Device::CreateIndexBuffer(UINT n, DWORD u, D3DFORMAT f, D3DPOOL p,
                                  IndexBufferHandle **out, HANDLE *) {
  if (!out || !(f == D3DFMT_INDEX16 || f == D3DFMT_INDEX32))
    return D3DERR_INVALIDCALL;
  *out = static_cast<IndexBufferHandle*>(backendCreateGeometry(true,n,u,f,p));
  return D3D_OK;
}
HRESULT Device::CreateRenderTarget(UINT w, UINT h, D3DFORMAT f,
                                   D3DMULTISAMPLE_TYPE ms, DWORD, WINBOOL,
                                   SurfaceHandle **out, HANDLE *) {
  if (!out || ms != D3DMULTISAMPLE_NONE)
    return D3DERR_INVALIDCALL;
  *out = new Surface(std::make_shared<TextureData>(
      w, h, 1, 1, f, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, renderer));
  return D3D_OK;
}
HRESULT Device::CreateDepthStencilSurface(UINT w, UINT h, D3DFORMAT f,
                                          D3DMULTISAMPLE_TYPE ms, DWORD,
                                          WINBOOL, SurfaceHandle **out,
                                          HANDLE *) {
  if (!out || ms != D3DMULTISAMPLE_NONE)
    return D3DERR_INVALIDCALL;
  *out = new Surface(std::make_shared<TextureData>(
      w, h, 1, 1, f, D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT, renderer));
  return D3D_OK;
}
HRESULT Device::CreateOffscreenPlainSurface(UINT w, UINT h, D3DFORMAT f,
                                            D3DPOOL p, SurfaceHandle **out,
                                            HANDLE *) {
  if (!out)
    return E_POINTER;
  *out =
      new Surface(std::make_shared<TextureData>(w, h, 1, 1, f, 0, p, renderer));
  return D3D_OK;
}
HRESULT Device::Clear(DWORD count, const D3DRECT *rects, DWORD flags,
                      D3DCOLOR c, float z, DWORD st) {
  if (count && !rects) return D3DERR_INVALIDCALL;
  std::vector<Scissor> regions;
  regions.reserve(count);
  for (DWORD i=0;i<count;++i)
    regions.push_back({rects[i].x1,rects[i].y1,rects[i].x2,rects[i].y2});
  return clearRegion({count,flags,c,z,st},regions.data());
}
HRESULT Device::clearRegion(const ClearRegion& region,const Scissor* rects) {
  const auto [count,flags,c,z,st]=region;
  if (count && !rects)
    return D3DERR_INVALIDCALL;
  float rgba[] = {float((c >> 16) & 255) / 255, float((c >> 8) & 255) / 255,
                  float(c & 255) / 255, float(c >> 24) / 255};
  auto color = state.colorTarget,
       depth = state.depthTarget;
  auto vp = state.viewport;
  if (!count && vp.x == 0 && vp.y == 0 && color && vp.width == color->width &&
      vp.height == color->height) {
    renderer->clear(color, depth, flags, rgba, z, st);
    return D3D_OK;
  }
  for (unsigned i = 0; i < std::max(1u, count); ++i) {
    int left = vp.x, top = vp.y, right = vp.x + vp.width,
        bottom = vp.y + vp.height;
    if (count) {
      left = std::max(left, rects[i].left);
      top = std::max(top, rects[i].top);
      right = std::min(right, rects[i].right);
      bottom = std::min(bottom, rects[i].bottom);
    }
    if (right > left && bottom > top) {
      uint32_t r[] = {uint32_t(left), uint32_t(top), uint32_t(right - left),
                      uint32_t(bottom - top)};
      renderer->clear(color, depth, flags, rgba, z, st, r);
    }
  }
  return D3D_OK;
}

struct ParticleCounters {
  uint64_t waterDraws=0, textureDraws=0, groupDraws=0, programMismatches=0, groupDiffuse=0, groupSpecular=0, groupLamp=0, groupDirectional=0, groupScreen=0;
  uint64_t groupMasks=0, groupProjections=0, groupGlass=0, fallbackSprites=0, fallbackLit=0, fallbackVehicle=0;
  uint64_t candidates = 0, flat = 0, indexed = 0, strips = 0,
           corrected = 0, vertices = 0, static2x = 0, modulate = 0,
           directStatic = 0, directSprites = 0, diffuse = 0, specular = 0, lamps = 0,
           fadedDriver = 0, fadedPaint = 0, glass = 0, shadowMasks = 0, projections = 0, hud = 0, overlays = 0, visibility = 0, unboundOverlays = 0;
};
static ParticleCounters particleCounters;
static DebugView debugMode(){static const auto mode=parseDebugView(std::getenv("FO2_DEBUG_VIEW"));return mode;}
static bool debugMaterials(){static const bool enabled=!(std::getenv("FO2_SSR_MATERIALS")&&std::string(std::getenv("FO2_SSR_MATERIALS"))=="0");return enabled;}
#ifndef FO2_NATIVE_ONLY
static void captureMaterial(const Draw& d){
  if(!fo2MetalRaceActive()||!debugMaterials()||(debugMode()!=DebugView::SSR&&debugMode()!=DebugView::SSRMask))return;
  const uint32_t cueBit=1u<<unsigned(d.material.cue);
  if(d.ps->capturedMaterialCues&cueBit)return;
  d.ps->capturedMaterialCues|=cueBit;
  static std::set<std::string> seen;
  auto key=pipelineShaderIdentity(*d.ps)+":"+std::to_string(unsigned(d.material.cue));
  if(seen.size()>=256||!seen.insert(key).second)return;
  const char* session=std::getenv("FO2_METAL_SESSION_DIR");if(!session)return;
  auto folder=std::filesystem::path(session);auto csv=folder/"materials.csv";
  const bool header=!std::filesystem::exists(csv);std::ofstream file(csv,std::ios::app);
  if(header)file<<"shader_hash,entry,cue,reflectivity,roughness,samplers,cube_samplers\n";
  file<<d.ps->hash<<','<<d.ps->entry<<','<<unsigned(d.material.cue)<<','<<d.material.reflectivity<<','<<d.material.roughness<<','<<d.ps->samplerMask<<','<<d.ps->cubeSamplerMask<<'\n';
  std::filesystem::create_directories(folder/"material-shaders");
  std::ofstream(folder/"material-shaders"/(std::to_string(d.ps->hash)+".metal"))<<d.ps->source;
}
#endif
static bool saveDiagnosticMark(const DiagnosticMark& mark,Renderer& renderer,const std::shared_ptr<Image>& shown,
    const std::shared_ptr<Image>& base,uint32_t frame,int64_t unixMs,double elapsedMs,bool frameSSR,const std::string& frameRTStatus){
  try{
    const char* session=std::getenv("FO2_METAL_SESSION_DIR");
    const auto root=session&&*session?std::filesystem::path(session)/"marks":std::filesystem::path("work/metal/marks");
    std::filesystem::create_directories(root);const auto slot=DiagnosticMarkQueue::slot(mark);
    const auto pending=root/(slot+".pending"),destination=root/slot;
    std::filesystem::remove_all(pending);std::filesystem::create_directory(pending);
    auto pixels=renderer.read(shown);if(pixels.size()!=size_t(shown->width)*shown->height*4)throw std::runtime_error("Mark screenshot size mismatch");
    {std::ofstream image(pending/"screen.ppm",std::ios::binary);
      fo2render::writeDiagnosticPPM(image,pixels,shown->width,shown->height);
      image.close();if(!image)throw std::runtime_error("Mark screenshot write failed");}
    bool reflection=false;if(debugMode()==DebugView::SSR||debugMode()==DebugView::SSRMask)
      reflection=renderer.captureReflectionDiagnostics((pending/"reflection").string(),base);
    std::ostringstream metadata;metadata.imbue(std::locale::classic());metadata<<std::setprecision(12);
    metadata<<"{\"id\":"<<mark.id<<",\"requested_frame\":"<<mark.requestedFrame<<",\"captured_present_frame\":"<<frame
      <<",\"captured_renderer_frame\":"<<renderer.frames()<<",\"requested_unix_ms\":"<<mark.requestedUnixMs<<",\"captured_unix_ms\":"<<unixMs
      <<",\"requested_elapsed_ms\":"<<mark.requestedElapsedMs<<",\"captured_elapsed_ms\":"<<elapsedMs<<",\"completed_unix_ms\":"<<diagnosticUnixMs()
      <<",\"ssr_enabled\":"<<(frameSSR?"true":"false")<<",\"debug_view\":"<<std::quoted(debugViewName(debugMode()))
      <<",\"rt_status\":"<<std::quoted(frameRTStatus)<<",\"reflection_ready\":"<<(reflection?"true":"false")
      <<",\"image\":\"screen.ppm\",\"reflection_directory\":\"reflection\",\"slot\":"<<std::quoted(slot)<<"}";
    {std::ofstream report(pending/"mark.json");report<<metadata.str()<<'\n';report.close();if(!report)throw std::runtime_error("Mark metadata write failed");}
    std::filesystem::remove_all(destination);std::filesystem::rename(pending,destination);
    {std::ofstream index(root/"index.jsonl",std::ios::app);index<<metadata.str()<<'\n';}
    std::printf("[FO2 MARK] saved id=%llu requested-frame=%u frame=%u renderer-frame=%llu elapsed-ms=%.1f reflection=%d path=%s\n",
      (unsigned long long)mark.id,mark.requestedFrame,frame,(unsigned long long)renderer.frames(),elapsedMs,int(reflection),destination.c_str());return true;
  }catch(const std::exception& error){std::fprintf(stderr,"[FO2 MARK] failed id=%llu frame=%u: %s\n",(unsigned long long)mark.id,frame,error.what());return false;}
}
struct FrontendStats { unsigned textured=0,color=0,paint=0,diffuse=0,glass=0,other=0; };
static thread_local FrontendStats frontendStats;
HRESULT Device::presentFrame() {
  const bool frameSSR=fo2MetalSSREnabled();
  auto image = back->view;
  bool debugReady=false;
  const bool captureScreenshot=screenshot.exchange(false);
  const bool debug=debugMode()!=DebugView::Off && fo2MetalRaceActive();
  const bool ssr=debugMode()==DebugView::SSR || debugMode()==DebugView::SSRMask;
  using P=FrameGraph::Pass;
  presentationGraph(debug,ssr,captureScreenshot,[&](P pass) {
    switch (pass) {
    case P::Reflections:
    case P::Debug: {
      auto view=pass==P::Reflections
        ? renderer->screenReflections(image,debugMode()==DebugView::SSRMask,debugMode()==DebugView::SSRMask||frameSSR)
        : renderer->debugView(debugMode());
      if (view) { image=view; debugReady=true; }
      break;
    }
    case P::Overlay: {
      fo2MetalSetDebugReady(debugReady);
      if(debugReady && presentCount.load()%60==0){
        if(const char* path=std::getenv("FO2_DEBUG_STATUS")){
          std::ofstream f(path);f << "{\"ready\":true,\"mode\":\"" << debugViewName(debugMode())
            << "\",\"frame\":" << presentCount.load() << ",\"width\":" << image->width << ",\"height\":" << image->height << "}\n";
        }
      }
      static auto start = std::chrono::steady_clock::now();
      static unsigned frames = 0;
      static char label[80] = "-- FPS";
      ++frames;
      auto now = std::chrono::steady_clock::now();
      double elapsed = std::chrono::duration<double>(now - start).count();
      if (elapsed >= 0.5) {
#ifdef FO2_PRODUCTION
        std::snprintf(label, sizeof(label), "%.1f FPS", frames / elapsed);
#else
        std::snprintf(label, sizeof(label), "METAL %.1f FPS | %.2f ms",
                      frames / elapsed, elapsed * 1000 / frames);
#endif
        frames = 0;
        start = now;
      }
      std::string overlay=showFps.load()?label:"";
#ifdef FO2_PRODUCTION
      if(showFps.load()) overlay += reflectionMode()==ReflectionMode::SSR ? " | SSR" : " | STANDARD";
      renderer->overlay(image, overlay.c_str());
#else
      if(reflectionMode()!=ReflectionMode::Legacy)overlay+=" | MODE "+std::string(reflectionModeName());
      if(debugMode()!=DebugView::Off)overlay += std::string(" | ")+(debugMode()==DebugView::Depth?"DEPTH":debugMode()==DebugView::Normals?"GEOMETRIC NORMALS":debugMode()==DebugView::SSRMask?(debugMaterials()?"SSR MATERIAL MASK":"SSR GEOMETRIC MASK"):frameSSR?(reflectionSSRPassEnabled()?"SSR ON [F8]":"RT MODE / SSR OFF [F8]"):"REFLECTIONS OFF [F8]")+
        (debugReady?"":(fo2MetalRaceActive()?" WAITING FOR DEPTH":" WAITING FOR RACE"));
      const std::string frameRTStatus=fo2MetalWaterTraceLabel();
      if(debugMode()==DebugView::SSR&&frameSSR)overlay+=frameRTStatus;
      const auto mark=diagnosticMarks.take();const auto markUnix=mark?diagnosticUnixMs():0;const auto markElapsed=mark?diagnosticElapsedMs():0;
      static std::string markLabel;static auto markShownUntil=std::chrono::steady_clock::time_point{};
      if(mark){markLabel="MARK "+std::to_string(mark->id);markShownUntil=now+std::chrono::seconds(3);}
      if(!markLabel.empty()&&now<markShownUntil)overlay=markLabel+" | "+overlay;
      else if(debugMode()!=DebugView::Off)overlay+=" | F6 MARK";
      renderer->overlay(image, overlay.c_str());
      if(mark){const bool saved=saveDiagnosticMark(*mark,*renderer,image,back->view,presentCount.load(),markUnix,markElapsed,frameSSR,frameRTStatus);
        markLabel="MARK "+std::to_string(mark->id)+(saved?" SAVED":" FAILED");markShownUntil=std::chrono::steady_clock::now()+std::chrono::seconds(3);}
#endif
#ifndef FO2_PRODUCTION
      if(derbyBenchmarkActive.load())sampleDerbyFrame(bool(mark)||captureScreenshot);
#endif
      break;
    }
    case P::Capture: {
        auto pixels = renderer->read(image);
        const char* captureDir=std::getenv("FO2_SCREENSHOT_DIR");
        const std::string folder=captureDir&&*captureDir?captureDir:"work/metal/captures";
        std::filesystem::create_directories(folder);
        std::ofstream file(folder+"/frame-" +
                               std::to_string(presentCount.load()) + ".ppm",
                           std::ios::binary);
        fo2render::writeDiagnosticPPM(file,pixels,image->width,image->height);
        if(debugMode()==DebugView::SSR||debugMode()==DebugView::SSRMask)
          renderer->captureReflectionDiagnostics(folder+"/ssr-inspect",back->view);
      break;
    }
    case P::Present: renderer->present(image); break;
    default: throw std::logic_error("Unexpected presentation pass");
    }
  });
  const auto frame = ++presentCount;
  if (fo2scene::coverage::inventory() && (frame%120==0 || fo2MetalRaceActive())) {
    auto& f=frontendStats;
    if (f.textured || f.color || f.paint || f.diffuse || f.glass || f.other) {
#ifdef FO2_NATIVE_ONLY
      constexpr auto unhandled="rejected";
#else
      constexpr auto unhandled="compatibility";
#endif
      std::fprintf(stderr,"[FO2 FRONTEND] frame=%u textured=%u color=%u paint=%u diffuse=%u glass=%u %s=%u\n",
                   unsigned(frame),f.textured,f.color,f.paint,f.diffuse,f.glass,unhandled,f.other);
      f={};
    }
  }
  if (fo2scene::strict::requested()) fo2scene::strict::window.present(frame,strictRace());
  if (frame%120==0 && textureStats()) textureStats()->report();
  if (frame % 300 == 0) {
    const auto &p = particleCounters;
    std::printf("[FO2 METAL PARTICLES] frame=%u candidates=%llu flat=%llu indexed=%llu strips=%llu corrected=%llu vertices=%llu static2x=%llu sprites=%llu direct_static=%llu direct_sprites=%llu\n",
        unsigned(frame), (unsigned long long)p.candidates, (unsigned long long)p.flat,
        (unsigned long long)p.indexed, (unsigned long long)p.strips,
        (unsigned long long)p.corrected, (unsigned long long)p.vertices,
        (unsigned long long)p.static2x, (unsigned long long)p.modulate,
        (unsigned long long)p.directStatic, (unsigned long long)p.directSprites);
    if (fo2scene::coverage::enabled())
      std::fprintf(stderr,"[FO2 LIT] frame=%u diffuse=%llu specular=%llu lamps=%llu glass=%llu masks=%llu projections=%llu faded_paint=%llu faded_driver=%llu\n",
          unsigned(frame),(unsigned long long)p.diffuse,(unsigned long long)p.specular,(unsigned long long)p.lamps,
          (unsigned long long)p.glass,(unsigned long long)p.shadowMasks,(unsigned long long)p.projections,
          (unsigned long long)p.fadedPaint,(unsigned long long)p.fadedDriver);
    if (fo2scene::coverage::enabled())
      std::fprintf(stderr,"[FO2 OVERLAY] frame=%u hud=%llu effects=%llu visibility=%llu unbound=%llu\n",
          unsigned(frame),(unsigned long long)p.hud,(unsigned long long)p.overlays,(unsigned long long)p.visibility,
          (unsigned long long)p.unboundOverlays);
    if (fo2scene::coverage::inventory())
      std::fprintf(stderr,"[FO2 GROUPS] frame=%u draws=%llu mismatches=%llu diffuse=%llu specular=%llu lamp=%llu directional=%llu screen=%llu texture=%llu water=%llu\n",
          unsigned(frame),(unsigned long long)p.groupDraws,(unsigned long long)p.programMismatches,
          (unsigned long long)p.groupDiffuse,(unsigned long long)p.groupSpecular,
          (unsigned long long)p.groupLamp,(unsigned long long)p.groupDirectional,(unsigned long long)p.groupScreen,
          (unsigned long long)p.textureDraws,(unsigned long long)p.waterDraws);
    if (fo2scene::coverage::inventory())
      std::fprintf(stderr,"[FO2 PASSES] frame=%u masks=%llu projections=%llu glass=%llu fallback_sprites=%llu fallback_lit=%llu fallback_vehicle=%llu\n",
          unsigned(frame),(unsigned long long)p.groupMasks,(unsigned long long)p.groupProjections,
          (unsigned long long)p.groupGlass,(unsigned long long)p.fallbackSprites,
          (unsigned long long)p.fallbackLit,(unsigned long long)p.fallbackVehicle);
    particleCounters = {};
  }
  return D3D_OK;
}
HRESULT Device::StretchRect(SurfaceHandle *from, const RECT *sr,
                            SurfaceHandle *to, const RECT *dr,
                            D3DTEXTUREFILTERTYPE filter) {
  auto* a=backendSurface(from);
  auto* b=backendSurface(to);
  if (!a || !b) return D3DERR_INVALIDCALL;
  return backendTransfer(fo2guest::blitRegion(*a->view,sr,*b->view,dr,filter==D3DTEXF_LINEAR),a,b) ? D3D_OK : D3DERR_INVALIDCALL;
}
HRESULT Device::UpdateSurface(SurfaceHandle *src, const RECT *rect,
                              SurfaceHandle *dst, const POINT *point) {
  auto* a=backendSurface(src);
  if (!a) return D3DERR_INVALIDCALL;
  return backendTransfer(fo2guest::uploadRegion(*a->view,rect,point),a,backendSurface(dst)) ? D3D_OK : D3DERR_INVALIDCALL;
}
HRESULT Device::UpdateTexture(TextureHandle* src,TextureHandle* dst) {
  return backendCopyTexture(backendTexture(src),backendTexture(dst)) ? D3D_OK : D3DERR_INVALIDCALL;
}
HRESULT Device::GetRenderTargetData(SurfaceHandle *src,SurfaceHandle *dst) {
  return backendTransfer({SurfaceTransfer::Kind::Readback},backendSurface(src),backendSurface(dst)) ? D3D_OK : D3DERR_INVALIDCALL;
}

HRESULT RenderContext::multiplyValue(uint32_t t,const TransformMatrix& value) {
  const auto& a=target().transforms[t];
  TransformMatrix r{};
  for (unsigned i = 0; i < 4; ++i)
    for (unsigned j = 0; j < 4; ++j)
      for (unsigned k = 0; k < 4; ++k)
        r.m[i][j] += a.m[i][k] * value.m[k][j];
  return transformValue(t,r);
}
Mask RenderContext::allMask(StateScope type) {
  Mask m;
  m.rs.set();
  m.textures.set();
  for (auto &b : m.ss)
    b.set();
  for (auto &b : m.tss)
    b.set();
  if (type != StateScope::Pixel) {
    m.vs = m.decl = m.fvf = m.viewport = m.scissor = m.indices = m.material =
        true;
    m.streams.set();
    m.frequencies.set();
    m.vf.set();
    m.vi.set();
    m.vb.set();
    for (auto &t : state.transforms)
      m.transforms.insert(t.first);
  }
  if (type != StateScope::Vertex) {
    m.ps = true;
    m.pf.set();
    m.pi.set();
    m.pb.set();
  }
  return m;
}
RecordedState::RecordedState(Device *d) : device(d) { d->retain(); }
void RecordedState::initialize(const State& s,Mask fields) {
  decltype(edits) next;
  const auto& m=fields;
  auto add=[&](auto edit) { next.emplace_back(std::move(edit)); };
  // Compile the selection once. Recapture only refreshes the stored
  // values, keeping the same slots, references and register storage.
  auto bind=[&](auto get,auto set) {
    add([get,set,value=get(s)](State& state,bool capture) mutable {
      if (capture) value=get(state);
      else set(state,value);
    });
  };
  auto memberSlot=[&](auto member) {
    bind([member](const State& src){ return src.*member; },
         [member](State& dst,const auto& value){ dst.*member=value; });
  };
  auto constants=[&](const auto& selected,auto member,unsigned width) {
    const auto& bank=s.*member;
    using T=typename std::decay_t<decltype(bank)>::value_type;
    for (unsigned i=0;i<selected.size();) {
      if (!selected[i]) { ++i; continue; }
      const unsigned first=i;
      while (i<selected.size() && selected[i]) ++i;
      std::vector<T> rows(bank.begin()+first*width,bank.begin()+i*width);
      add([member,first,width,rows=std::move(rows)](State& dst,bool capture) mutable {
        auto& target=dst.*member;
        auto* start=target.data()+first*width;
        if (capture) {
          std::copy_n(start,rows.size(),rows.begin());
          return;
        }
        std::copy(rows.begin(),rows.end(),start);
        if constexpr (std::is_same_v<T,float>)
          fo2guest::updateMaterial(dst.properties,&target==&dst.vsF,first,rows.data(),rows.size()/4);
      });
    }
  };
  constants(m.vf,&State::vsF,4);
  constants(m.pf,&State::psF,4);
  constants(m.vi,&State::vsI,4);
  constants(m.pi,&State::psI,4);
  constants(m.vb,&State::vsB,1);
  constants(m.pb,&State::psB,1);
  for (unsigned i=0;i<m.rs.size();++i)
    if (m.rs[i]) bind([i](const State& d){ return d.rs[i]; },
                      [i](State& d,DWORD v){ if (d.rs[i]!=v) d.renderValue(i,v); });
  for (unsigned i=0;i<16;++i) {
    for (unsigned j=0;j<16;++j)
      if (m.ss[i][j]) bind([i,j](const State& d){ return d.ss[i][j]; },
                           [i,j](State& d,DWORD v){ if (d.ss[i][j]!=v) d.samplerValue(i,j,v); });
    // Refresh derived image and buffer views even when the owner is unchanged.
    if (m.textures[i]) bind([i](const State& d){ return d.textures[i]; },
                            [i](State& d,const auto& v){ d.textureSlot(i,v); });
    if (m.streams[i]) bind([i](const State& d){
      return std::make_tuple(d.streams[i],d.offsets[i],d.strides[i]);
    },[i](State& d,const auto& v){
      d.streamSlot(i,std::get<0>(v),std::get<1>(v),std::get<2>(v));
    });
    if (m.frequencies[i]) bind([i](const State& d){ return d.frequencies[i]; },
                               [i](State& d,UINT v){ d.streamRate(i,v); });
  }
  for (unsigned i=0;i<8;++i)
    for (unsigned j=0;j<33;++j)
      if (m.tss[i][j]) bind([i,j](const State& d){ return d.tss[i][j]; },
                            [i,j](State& d,DWORD v){ d.tss[i][j]=v; });
  if (m.vs) bind([](const State& d){ return d.vs; },
                 [](State& d,const auto& v){ if (d.vs!=v) d.vertexSlot(v); });
  if (m.ps) bind([](const State& d){ return d.ps; },
                 [](State& d,const auto& v){ if (d.ps!=v) d.pixelSlot(v); });
  if (m.decl || m.fvf) memberSlot(&State::layout);
  if (m.decl) memberSlot(&State::declaration);
  if (m.fvf) memberSlot(&State::fvf);
  if (m.indices) bind([](const State& d){ return d.indices; },
                      [](State& d,const auto& v){ d.indexSlot(v); });
  if (m.viewport) memberSlot(&State::viewport);
  if (m.scissor) memberSlot(&State::scissor);
  if (m.material) memberSlot(&State::material);
  for (auto k:m.transforms)
    bind([k](const State& d){ return d.transforms.at(k); },
         [k](State& d,const auto& v){ d.transforms[k]=v; });
  edits.swap(next);
}
RecordedState::~RecordedState() { device->release(); }
HRESULT RecordedState::capture() {
  for (const auto& edit:edits) edit(device->state,true);
  return D3D_OK;
}
HRESULT RecordedState::apply() {
  for (const auto& edit:edits) edit(device->state,false);
  return D3D_OK;
}
HRESULT Device::EndStateBlock(BlockHandle **out) {
  if (!out || !recording)
    return D3DERR_INVALIDCALL;
  *out = backendReserveBlock(this);
  backendStateBlock(this,backendSnapshot(*out),fo2render::BlockAction::Finish);
  return D3D_OK;
}
HRESULT Device::CreateStateBlock(D3DSTATEBLOCKTYPE t,
                                 BlockHandle **out) {
  if (!out || t < D3DSBT_ALL || t > D3DSBT_VERTEXSTATE)
    return D3DERR_INVALIDCALL;
  auto* block = new StateBlock(this);
  const auto scope=t==D3DSBT_PIXELSTATE ? StateScope::Pixel :
                   t==D3DSBT_VERTEXSTATE ? StateScope::Vertex : StateScope::All;
  block->snapshot.initialize(state,allMask(scope));
  *out = block;
  return D3D_OK;
}
static std::vector<D3DVERTEXELEMENT9> fvfElements(DWORD f) {
  std::vector<D3DVERTEXELEMENT9> e;
  WORD offset = 0;
  auto add = [&](BYTE type, BYTE usage, BYTE idx, unsigned size) {
    e.push_back({0, offset, type, 0, usage, idx});
    offset += size;
  };
  auto pos = f & D3DFVF_POSITION_MASK;
  if (pos == D3DFVF_XYZ)
    add(D3DDECLTYPE_FLOAT3, D3DDECLUSAGE_POSITION, 0, 12);
  else if (pos == D3DFVF_XYZRHW)
    add(D3DDECLTYPE_FLOAT4, D3DDECLUSAGE_POSITIONT, 0, 16);
  else
    throw std::runtime_error("Unsupported fixed-function position FVF");
  if (f & D3DFVF_NORMAL)
    add(D3DDECLTYPE_FLOAT3, D3DDECLUSAGE_NORMAL, 0, 12);
  if (f & D3DFVF_PSIZE)
    add(D3DDECLTYPE_FLOAT1, D3DDECLUSAGE_PSIZE, 0, 4);
  if (f & D3DFVF_DIFFUSE)
    add(D3DDECLTYPE_D3DCOLOR, D3DDECLUSAGE_COLOR, 0, 4);
  if (f & D3DFVF_SPECULAR)
    add(D3DDECLTYPE_D3DCOLOR, D3DDECLUSAGE_COLOR, 1, 4);
  unsigned count = (f & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
  if (count>8) throw std::runtime_error("Invalid FVF texture count");
  for (unsigned i = 0; i < count; ++i) {
    unsigned bits = (f >> (16 + i * 2)) & 3, n = bits == 0   ? 2
                                                 : bits == 1 ? 3
                                                 : bits == 2 ? 4
                                                             : 1;
    add(n - 1, D3DDECLUSAGE_TEXCOORD, i, n * 4);
  }
  return e;
}
#ifndef FO2_NATIVE_ONLY
static std::shared_ptr<Shader>
fixedVertex(const State &state, const std::vector<D3DVERTEXELEMENT9> &elements,
            bool transformed) {
  std::string s =
      "#include <metal_stdlib>\nusing namespace metal;\nstruct Input {\n";
  unsigned pos = 0;
  int colors[2] = {-1, -1}, uv[8];
  std::fill_n(uv, 8, -1);
  for (unsigned i = 0; i < elements.size(); ++i) {
    s += "float4 v" + std::to_string(i) + " [[attribute(" + std::to_string(i) +
         ")]];\n";
    if (elements[i].Usage == D3DDECLUSAGE_POSITION ||
        elements[i].Usage == D3DDECLUSAGE_POSITIONT)
      pos = i;
    if (elements[i].Usage == D3DDECLUSAGE_COLOR && elements[i].UsageIndex < 2)
      colors[elements[i].UsageIndex] = i;
    if (elements[i].Usage == D3DDECLUSAGE_TEXCOORD &&
        elements[i].UsageIndex < 8)
      uv[elements[i].UsageIndex] = i;
  }
  s += "};struct Output {float4 position [[position]];float4 color0 "
       "[[user(color0)]];float4 color1 [[user(color1)]];float4 fog "
       "[[user(fog)]];";
  for (unsigned i = 0; i < 8; ++i)
    s += "float4 tc" + std::to_string(i) + " [[user(texcoord" +
         std::to_string(i) + ")]];";
  s += "};\nvertex Output fo2_vertex(Input input [[stage_in]],constant float4* "
       "c [[buffer(0)]],constant float* fx [[buffer(30)]]) { Output "
       "output;float4 p=input.v" +
       std::to_string(pos) + ";";
  if (transformed)
    s += "float "
         "w=p.w!=0?1.0/p.w:1.0;output.position=float4(((p.x-fx[16]+0.5)*2.0/"
         "fx[18]-1.0)*w,(1.0-(p.y-fx[17]+0.5)*2.0/fx[19])*w,p.z*w,w);";
  else
    s +=
        "p.w=1;output.position=float4(dot(p,c[0]),dot(p,c[1]),dot(p,c[2]),dot("
        "p,c[3]));output.position.xy+=float2(fx[20],fx[21])*output.position.w;";
  for (unsigned i = 0; i < 2; ++i) {
    int a = colors[i];
    std::string value =
        a < 0 ? (i ? "float4(0)" : "float4(1)")
              : "input.v" + std::to_string(a) +
                    (elements[a].Type == D3DDECLTYPE_D3DCOLOR ? ".zyxw" : "");
    s += "output.color" + std::to_string(i) + "=" + value + ";";
  }
  s += transformed ? "output.fog=float4(output.color1.a);"
                   : "output.fog=float4(1);";
  for (unsigned i = 0; i < 8; ++i) {
    auto index = state.tss[i][D3DTSS_TEXCOORDINDEX];
    if (index >= 8) {
      if (state.tss[i][D3DTSS_COLOROP] != D3DTOP_DISABLE)
        throw std::runtime_error(
            "Generated texture coordinates are unsupported");
      index = 0;
    }
    auto a = uv[index];
    std::string value = a < 0 ? "float4(0)" : "input.v" + std::to_string(a);
    if (state.tss[i][D3DTSS_TEXTURETRANSFORMFLAGS] & 0xff) {
      s += "{float4 t=" + value + ";output.tc" + std::to_string(i) + "=float4(";
      for (unsigned j = 0; j < 4; ++j)
        s += (j ? "," : "") + std::string("dot(t,c[") +
             std::to_string(4 + i * 4 + j) + "])";
      s += ");}";
    } else
      s += "output.tc" + std::to_string(i) + "=" + value + ";";
  }
  s += "return output;}";
  auto shader = std::make_shared<Shader>();
  shader->source = s;
  shader->entry = "fo2_vertex";
  shader->vertex = true;
  shader->hash = shaderHash(s.data(), s.size());
  for (unsigned i = 0; i < elements.size(); ++i)
    shader->inputs.push_back({i, elements[i].Usage, elements[i].UsageIndex});
  return shader;
}
static std::shared_ptr<Shader> fixedPixel(const State &state,
                                          const Shader &vs) {
  std::string fields, aliases, arguments, body;
  uint32_t samplerMask = 0, cubeMask = 0;
  std::map<std::string, std::string> inputFields;
  auto input = [&](std::string field, std::string semantic,
                   std::string fallback) {
    auto found = inputFields.find(semantic);
    if (found != inputFields.end())
      return found->second;
    if (vs.source.find("[[user(" + semantic + ")]]") != std::string::npos) {
      fields += "float4 " + field + " [[user(" + semantic + ")]];";
      return inputFields[semantic] = std::string("input.") + field;
    }
    return fallback;
  };
  auto diffuse = input("diffuse", "color0", "float4(1)"),
       specular = input("specular", "color1", "float4(0)"),
       fog = input("fog", "fog", "float4(1)");
  for (unsigned i = 0; i < 8; ++i) {
    auto &t = state.tss[i];
    if (t[D3DTSS_COLOROP] == D3DTOP_DISABLE)
      break;
    const auto& texture=state.sampled[i].image;
    FFPStage st{t[D3DTSS_COLOROP],
                t[D3DTSS_COLORARG0],
                t[D3DTSS_COLORARG1],
                t[D3DTSS_COLORARG2],
                t[D3DTSS_ALPHAOP],
                t[D3DTSS_ALPHAARG0],
                t[D3DTSS_ALPHAARG1],
                t[D3DTSS_ALPHAARG2],
                t[D3DTSS_RESULTARG],
                t[D3DTSS_TEXCOORDINDEX],
                t[D3DTSS_TEXTURETRANSFORMFLAGS],
                texture ? (texture->faces == 6 ? 2 : 1) : 0};
    unsigned tc = state.vs ? st.texCoordIndex : i;
    if (tc >= 8)
      throw std::runtime_error("Invalid fixed-function texture coordinate");
    auto coord = input("tc" + std::to_string(i),
                       "texcoord" + std::to_string(tc), "float4(0)");
    std::string number = std::to_string(i);
    if (st.texType) {
      samplerMask |= 1u << i;
      if (st.texType == 2)
        cubeMask |= 1u << i;
      arguments += ",texture" + std::string(st.texType == 2 ? "cube" : "2d") +
                   "<float> image" + number + " [[texture(" + number +
                   ")]],sampler sample" + number + " [[sampler(" + number +
                   ")]]";
      std::string uv = coord + (st.texType == 2 ? ".xyz" : ".xy");
      if (st.transformFlags & D3DTTFF_PROJECTED) {
        unsigned n = st.transformFlags & 255;
        uv = "(" + uv + "/" + coord +
             (n == 2   ? ".y"
              : n == 3 ? ".z"
                       : ".w") +
             ")";
      }
      body += "tex=image" + number + ".sample(sample" + number + "," + uv +
              ",bias(fo2fx[" + std::to_string(32 + i) + "]));";
    } else
      body += "tex=float4(1);";
    std::string target = st.resultArg == D3DTA_TEMP ? "tmp" : "cur";
    body +=
        "{float4 stage_constant=c[" + std::to_string(i + 1) +
        "];float3 rgb=" + ffpOp(st.colorOp, st, false) + ";float a=" +
        (st.alphaOp == D3DTOP_DISABLE ? "cur.a" : ffpOp(st.alphaOp, st, true)) +
        ";" + target + "=clamp(float4(rgb,a),0.0,1.0);}";
  }
  std::string source = "#include <metal_stdlib>\nusing namespace metal;\n";
  if (!fields.empty())
    source += "struct Input{" + fields + "};";
  source += "fragment float4 fo2_fragment(";
  if (!fields.empty())
    source += "Input input [[stage_in]],";
  source += "float4 position [[position]],constant float* fo2fx "
            "[[buffer(30)]],constant float4* c [[buffer(0)]]" +
            arguments + "){float4 v_diffuse=" + diffuse +
            ",v_specular=" + specular +
            ",u_tfactor=c[0],cur=v_diffuse,tmp=float4(0),tex=float4(1);" + body;
  if (state.rs[D3DRS_SPECULARENABLE])
    source += "cur.rgb=clamp(cur.rgb+v_specular.rgb,0.0,1.0);";
  source += pixelEffects("cur", "position", fog + ".x") + "return cur;}";
  auto shader = std::make_shared<Shader>();
  shader->source = source;
  shader->samplerMask = samplerMask;
  shader->cubeSamplerMask = cubeMask;
  shader->entry = "fo2_fragment";
  shader->hash = shaderHash(source.data(), source.size());
  return shader;
}
#endif
static Blend blendValue(DWORD v) {
  switch (v) {
  case D3DBLEND_ZERO:
    return Blend::Zero;
  case D3DBLEND_ONE:
    return Blend::One;
  case D3DBLEND_SRCCOLOR:
    return Blend::SrcColor;
  case D3DBLEND_INVSRCCOLOR:
    return Blend::InvSrcColor;
  case D3DBLEND_SRCALPHA:
    return Blend::SrcAlpha;
  case D3DBLEND_INVSRCALPHA:
    return Blend::InvSrcAlpha;
  case D3DBLEND_DESTALPHA:
    return Blend::DstAlpha;
  case D3DBLEND_INVDESTALPHA:
    return Blend::InvDstAlpha;
  case D3DBLEND_DESTCOLOR:
    return Blend::DstColor;
  case D3DBLEND_INVDESTCOLOR:
    return Blend::InvDstColor;
  case D3DBLEND_SRCALPHASAT:
    return Blend::SrcAlphaSat;
  case D3DBLEND_BLENDFACTOR:
    return Blend::Constant;
  case D3DBLEND_INVBLENDFACTOR:
    return Blend::InvConstant;
  default:
    throw std::runtime_error("Unsupported Metal blend factor");
  }
}
#include "scene_sprites.inc"
#include "scene_lit_material.inc"
#include "scene_vehicle_pass.inc"
#include "scene_overlay.inc"

template<class Parameters> static void bindLighting(Draw& d,fo2scene::LitMaterial kind,const Parameters& params) {
  using Kind=fo2scene::LitMaterial;
  if (kind==Kind::Window)
    vehiclePass::window(d,params.vehicle(fo2render::VehicleSurface::LitWindow),true);
  else if (kind==Kind::Texture)
    bindLitTexture(d,params.sprite(fo2scene::Sprite::Modulate));
  else if (kind==Kind::Driver)
    bindDriver(d,params.driver(),params.modulation());
  else
    bindLitMaterial(d,kind,params.lighting(kind),kind==Kind::Directional ? LitPixelParameters{} : params.modulation());
}

#ifndef FO2_NATIVE_ONLY
static std::vector<D3DVERTEXELEMENT9> vertexElements(const State& state) {
  std::vector<D3DVERTEXELEMENT9> elements;
  if (auto dec = state.declaration.get()) {
    for (auto e : dec->elements)
      if (e.Stream != 0xff)
        elements.push_back(e);
  } else
    elements = fvfElements(state.fvf);
  return elements;
}
#endif
// Preserve raw guest values for Get* and partial state blocks. Translate
// changed fields here so both draw paths consume the same native state.
void State::samplerValue(uint32_t slot,uint32_t key,DWORD v) {
  ss[slot][key]=v;
  auto& sm=pipeline.samplers[slot];
  switch (key) {
  case D3DSAMP_MINFILTER: sm.minLinear = v != D3DTEXF_POINT; break;
  case D3DSAMP_MAGFILTER: sm.magLinear = v != D3DTEXF_POINT; break;
  case D3DSAMP_ADDRESSU: sm.address[0]=v; break;
  case D3DSAMP_ADDRESSV: sm.address[1]=v; break;
  case D3DSAMP_ADDRESSW: sm.address[2]=v; break;
  case D3DSAMP_MIPFILTER:
    sm.mipLinear=v==D3DTEXF_LINEAR;
    sm.mipEnabled=v!=D3DTEXF_NONE;
    break;
  case D3DSAMP_MAXMIPLEVEL: sm.minLod = v; break;
  case D3DSAMP_MAXANISOTROPY: sm.maxAnisotropy = v; break;
  case D3DSAMP_MIPMAPLODBIAS: sm.lodBias = asFloat(v); break;
  case D3DSAMP_SRGBTEXTURE:
    if (v) pipeline.srgbMask|=1u<<slot;
    else pipeline.srgbMask&=~(1u<<slot);
    break;
  }
}
void State::renderValue(uint32_t key,DWORD v) {
  rs[key]=v;
  auto& r=pipeline.raster;
  switch (key) {
  case D3DRS_SRGBWRITEENABLE: pipeline.colorSrgb = v; break;
  case D3DRS_ZENABLE: r.depthOn = v; break;
  case D3DRS_ZWRITEENABLE: r.depthWrite = v; break;
  case D3DRS_ZFUNC: r.depthCompare = Compare(std::max(1u, v) - 1); break;
  case D3DRS_FILLMODE: r.fill = v != D3DFILL_SOLID; break;
  case D3DRS_COLORWRITEENABLE: r.colorMask = v; break;
  case D3DRS_ALPHABLENDENABLE: r.blendOn = v; break;
  case D3DRS_SRCBLEND: r.src = blendValue(v); break;
  case D3DRS_DESTBLEND: r.dst = blendValue(v); break;
  case D3DRS_BLENDOP: r.blend = BlendOp(std::max(1u, v) - 1); break;
  case D3DRS_SCISSORTESTENABLE: r.scissorOn = v; break;
  case D3DRS_STENCILENABLE: r.stencilOn = v; break;
  case D3DRS_STENCILFUNC: r.stencilCompare = Compare(std::max(1u, v) - 1); break;
  case D3DRS_STENCILFAIL: r.stencilFail = StencilOp(std::max(1u, v) - 1); break;
  case D3DRS_STENCILZFAIL: r.stencilDepthFail = StencilOp(std::max(1u, v) - 1); break;
  case D3DRS_STENCILPASS: r.stencilPass = StencilOp(std::max(1u, v) - 1); break;
  case D3DRS_TWOSIDEDSTENCILMODE: r.twoSidedStencil = v; break;
  case D3DRS_CCW_STENCILFUNC: r.backStencilCompare = Compare(std::max(1u, v) - 1); break;
  case D3DRS_CCW_STENCILFAIL: r.backStencilFail = StencilOp(std::max(1u, v) - 1); break;
  case D3DRS_CCW_STENCILZFAIL: r.backStencilDepthFail = StencilOp(std::max(1u, v) - 1); break;
  case D3DRS_CCW_STENCILPASS: r.backStencilPass = StencilOp(std::max(1u, v) - 1); break;
  case D3DRS_STENCILMASK: r.stencilRead = v; break;
  case D3DRS_STENCILWRITEMASK: r.stencilWrite = v; break;
  case D3DRS_STENCILREF: r.stencilRef = v; break;
  case D3DRS_DEPTHBIAS: r.depthBias = asFloat(v); break;
  case D3DRS_SLOPESCALEDEPTHBIAS: r.slopeBias = asFloat(v); break;
  case D3DRS_ALPHATESTENABLE: pipeline.alphaFog[0] = v; break;
  case D3DRS_ALPHAFUNC: pipeline.alphaFog[1] = v; break;
  case D3DRS_ALPHAREF: pipeline.alphaFog[2] = float(v & 255) / 255; break;
  case D3DRS_FOGENABLE: pipeline.alphaFog[3] = v; break;
  case D3DRS_FOGTABLEMODE: pipeline.alphaFog[4] = v; break;
  case D3DRS_FOGSTART: pipeline.alphaFog[5] = asFloat(v); break;
  case D3DRS_FOGEND: pipeline.alphaFog[6] = asFloat(v); break;
  case D3DRS_FOGDENSITY: pipeline.alphaFog[7] = asFloat(v); break;
  case D3DRS_CULLMODE: r.cull=v==D3DCULL_CW ? 1 : v==D3DCULL_CCW ? 2 : 0; break;
  case D3DRS_SEPARATEALPHABLENDENABLE: pipeline.separateAlpha=v; break;
  case D3DRS_SRCBLENDALPHA: r.srcAlpha=blendValue(v); break;
  case D3DRS_DESTBLENDALPHA: r.dstAlpha=blendValue(v); break;
  case D3DRS_BLENDOPALPHA: r.blendAlpha=BlendOp(std::max(1u,v)-1); break;
  case D3DRS_BLENDFACTOR:
    r.blendColor[0]=float((v>>16)&255)/255;
    r.blendColor[1]=float((v>>8)&255)/255;
    r.blendColor[2]=float(v&255)/255;
    r.blendColor[3]=float(v>>24)/255;
    break;
  case D3DRS_FOGCOLOR:
    pipeline.alphaFog[8]=float((v>>16)&255)/255;
    pipeline.alphaFog[9]=float((v>>8)&255)/255;
    pipeline.alphaFog[10]=float(v&255)/255;
    break;
  }
}
static void identifyHud(const DrawState& state,Draw& d,const float* clip,bool orthographicModulate=false) {
  const auto& r=d.raster;
  const auto& vp=state.viewport;
  const auto vs=state.vertexProgram,ps=state.pixelProgram;
  if (orthographicModulate || (vs && ps && knownHudVertex(vs.hash,vs.bytes))) {
    const auto& slot=state.sampled[0];
    const auto& texture=slot.image;
    const DWORD usage=(slot.renderTarget ? D3DUSAGE_RENDERTARGET : 0) |
                      (slot.depthStencil ? D3DUSAGE_DEPTHSTENCIL : 0);
    const bool ordinary=texture&&texture->faces==1&&
      !(texture->width==vp.width&&texture->height==vp.height);
    const bool alpha=r.blendOn&&r.src==Blend::SrcAlpha&&r.dst==Blend::InvSrcAlpha&&r.blend==BlendOp::Add;
    d.hudBoundary=orthographicModulate ? hudTextureBoundary(alpha,usage!=0,ordinary) :
        knownHudBoundary(vs.hash,vs.bytes,ps.hash,ps.bytes,clip+12,r.depthOn,alpha,usage!=0,ordinary);
    if(debugMode()!=DebugView::Off&&fo2MetalRaceActive()){
      const auto w=clip+12;
      const bool ortho=std::abs(w[0])+std::abs(w[1])+std::abs(w[2])<1e-6f&&std::abs(w[3]-1)<1e-6f;
      if(ortho){
        static std::set<uint64_t> logged;
        uint64_t key=(uint64_t(r.src)<<32)|(uint64_t(r.dst)<<24)|(uint64_t(r.depthOn)<<16)|(uint64_t(r.blendOn)<<15)|
          (uint64_t(usage)<<1)|uint64_t(d.hudBoundary);
        if(logged.size()<16&&logged.insert(key).second)
          std::printf("[FO2 HUD BOUNDARY] accepted=%d vs=%016llx ps=%016llx depth=%d blend=%d/%u/%u texture=%ux%u usage=%08x ordinary=%d\n",
            int(d.hudBoundary),(unsigned long long)vs.hash,(unsigned long long)ps.hash,int(r.depthOn),int(r.blendOn),unsigned(r.src),unsigned(r.dst),
            texture?texture->width:0,texture?texture->height:0,usage,int(ordinary));
      }
    }
  }
}

#ifndef FO2_NATIVE_ONLY
Draw Device::prepare() {
  Draw d;
  d.captureMaterial=true;
  state.bindTargets(d);
  if (!d.color)
    throw std::runtime_error("No color render target");
  auto elements=vertexElements(state);
  uint32_t colors = 0, cubes = 0;
  std::array<MaterialCue,2> trackMaterials{};
  for (unsigned i = 0; i < 16; ++i) {
    const auto& tex=state.sampled[i].image;
    if (tex) {
      d.textures[i] = tex;
      if(i<trackMaterials.size())trackMaterials[i]=tex->trackMaterial;
      if (tex->faces == 6)
        cubes |= 1u << i;
    }
    state.pipeline.bindSampler(d,i);
  }
  state.bindGeometry(d);
  const auto sprite=sceneSprite(state,state.materials().clip());
  if (sprite!=fo2scene::Sprite::None) {
    bindSprite(d,sprite,state.materials().sprite(sprite));
    if (sprite==fo2scene::Sprite::Static2x || sprite==fo2scene::Sprite::Tinted2x) ++particleCounters.static2x;
    else ++particleCounters.modulate;
  } else if (auto vs = state.vs.get()) {
    auto plain = vs->translated(0, 0);
    for (auto a : plain->inputs)
      for (auto e : elements)
        if (e.Usage == a[1] && e.UsageIndex == a[2] &&
            e.Type == D3DDECLTYPE_D3DCOLOR)
          colors |= 1u << a[0];
    d.vs = vs->translated(colors, 0);
    d.vsConstants = packConstants(*d.vs, state.vsF.data(), state.vsI.data(),
                                  state.vsB.data());
  } else {
    bool transformed =
        std::any_of(elements.begin(), elements.end(),
                    [](auto e) { return e.Usage == D3DDECLUSAGE_POSITIONT; });
    d.vs = fixedVertex(state, elements, transformed);
    TransformMatrix w = state.transforms[D3DTS_WORLD],
              v = state.transforms[D3DTS_VIEW],
              p = state.transforms[D3DTS_PROJECTION], wv{}, wvp{};
    for (unsigned i = 0; i < 4; ++i)
      for (unsigned j = 0; j < 4; ++j)
        for (unsigned k = 0; k < 4; ++k)
          wv.m[i][j] += w.m[i][k] * v.m[k][j];
    for (unsigned i = 0; i < 4; ++i)
      for (unsigned j = 0; j < 4; ++j)
        for (unsigned k = 0; k < 4; ++k)
          wvp.m[i][j] += wv.m[i][k] * p.m[k][j];
    float c[144]{};
    for (unsigned i = 0; i < 4; ++i)
      for (unsigned j = 0; j < 4; ++j)
        c[i * 4 + j] = wvp.m[j][i];
    for (unsigned n = 0; n < 8; ++n) {
      auto m = state.transforms[D3DTRANSFORMSTATETYPE(D3DTS_TEXTURE0 + n)];
      for (unsigned i = 0; i < 4; ++i)
        for (unsigned j = 0; j < 4; ++j)
          c[16 + n * 16 + i * 4 + j] = m.m[j][i];
    }
    d.vsConstants.resize(sizeof(c));
    std::memcpy(d.vsConstants.data(), c, sizeof(c));
  }
  if (sprite==fo2scene::Sprite::None) {
    if (auto ps = state.ps.get()) {
      d.ps = ps->translated(
          0, cubes, d.vs->source.find("[[user(fog)]]") != std::string::npos);
      d.psConstants = packConstants(*d.ps, state.psF.data(), state.psI.data(),
                                    state.psB.data());
    } else {
      d.ps = fixedPixel(state, *d.vs);
      float c[36]{};
      auto color = [&](DWORD value, float *dest) {
        dest[0] = float((value >> 16) & 255) / 255;
        dest[1] = float((value >> 8) & 255) / 255;
        dest[2] = float(value & 255) / 255;
        dest[3] = float(value >> 24) / 255;
      };
      color(state.rs[D3DRS_TEXTUREFACTOR], c);
      for (unsigned i = 0; i < 8; ++i)
        color(state.tss[i][D3DTSS_CONSTANT], c + 4 + i * 4);
      d.psConstants.resize(sizeof(c));
      std::memcpy(d.psConstants.data(), c, sizeof(c));
    }
  }
  for (auto a : d.vs->inputs) {
    auto found = std::find_if(elements.begin(), elements.end(), [&](auto e) {
      return (e.Usage == a[1] || (a[1] == D3DDECLUSAGE_POSITION &&
                                  e.Usage == D3DDECLUSAGE_POSITIONT)) &&
             e.UsageIndex == a[2];
    });
    if (found == elements.end())
      throw std::runtime_error("Missing vertex declaration semantic " +
                               std::to_string(a[1]) + ":" +
                               std::to_string(a[2]));
    auto e = *found;
    if (e.Type == D3DDECLTYPE_UDEC3 || e.Type == D3DDECLTYPE_DEC3N ||
        e.Type > D3DDECLTYPE_FLOAT16_4)
      throw std::runtime_error("Unsupported vertex element type");
    d.attributes.push_back(
        {a[0], e.Stream, e.Offset,
         static_cast<Element>(e.Type >= D3DDECLTYPE_FLOAT16_2 ? e.Type - 2
                                                              : e.Type)});
  }
  state.bindRaster(d);
  auto &r=d.raster;
  auto &rs=state.rs;
  auto &vp=state.viewport;
  identifyHud(state,d,state.materials().clip());
  static const auto reflectionProfile=reflectionMode();
  const auto cubeProgram=reflectionProfile==ReflectionMode::SSR ? d.ps->rtSurface : MaterialCue::EnvironmentCube;
  d.material=classifyMaterial(d.ps->samplerMask & d.ps->cubeSamplerMask & cubes,
      bool(state.ps),bool(rs[D3DRS_SPECULARENABLE]),state.material.specular.r,state.material.specular.g,
      state.material.specular.b,state.material.power,cubeProgram);
  const bool rtSurfaces=reflectionProfile==ReflectionMode::RT;
  if(rtSurfaces && state.ps && d.material.cue==MaterialCue::EnvironmentCube)
    d.material=rtSurfaceMaterial(d.ps->rtSurface);
  static const bool carProbe=carProbeRequested();
  // This is the shared body-paint shader, with both environment stages bound.
  if(carProbe&&d.ps->hash==17901388520841627836ull&&(cubes&10)==10&&!r.blendOn&&r.depthWrite)
    d.material.cue=MaterialCue::CarBody;
  if(d.ps->terrainSpecularMask){
    d.material={};
    if(terrainSpecularPass(d.ps->samplerMask,cubes,r.depthOn,r.depthWrite,r.blendOn,
                           bool(rs[D3DRS_ALPHATESTENABLE]),r.stencilOn))
      d.material=terrainSpecularMaterial();
  }
  // pro_lightmapped_spec binds Colormap in s0 and the tiled surface in s1.
  unsigned surfaceSlot=d.ps->terrainSpecularMask?1:0;
  auto trackMaterial=trackMaterials[surfaceSlot];
  if(rtSurfaces && trackMaterial!=MaterialCue::Unknown && (d.ps->samplerMask&(1u<<surfaceSlot)) && !(cubes&(1u<<surfaceSlot)) &&
     r.depthOn && r.depthWrite && !r.blendOn && !r.stencilOn && !rs[D3DRS_ALPHATESTENABLE] &&
     (d.material.cue==MaterialCue::Unknown || d.material.cue==MaterialCue::DiffuseLighting || d.material.cue==MaterialCue::TerrainSpecular))
    d.material=rtSurfaceMaterial(trackMaterial);
  if(state.vs && debugMode()!=DebugView::Off)d.debugProjection=extractDebugProjection(state.materials().clip(d.vs->driverSkin));
  if(auto ps=state.ps.get();ps&&worldWaterBytecode(ps->codeHash,ps->bytecode.size())){
    // A known water program in an unsupported pass must not fall back to the
    // generic cube hint and reconstruct the underwater terrain as its surface.
    d.material={};
    const bool accepted=worldWaterProgram(ps->codeHash,ps->bytecode.size(),d.ps->samplerMask&d.ps->cubeSamplerMask&cubes,
      r.blendOn&&r.src==Blend::One&&r.dst==Blend::InvSrcAlpha&&r.blend==BlendOp::Add&&r.depthCompare==Compare::LessEqual,
      r.depthOn,r.depthWrite,bool(rs[D3DRS_ALPHATESTENABLE]),r.stencilOn);
    if(accepted){
      d.material=worldWaterMaterial();
      d.waterBasisValid=d.debugProjection.valid&&waterViewBasis(state.vsF.data(),d.waterBasis);
      if(d.waterBasisValid && fo2MetalRaceActive() && debugMaterials() && waterLegacyCubeDisabled() &&
         (debugMode()==DebugView::SSR || debugMode()==DebugView::SSRMask)){
        d.effects[worldWaterDisableReflectionSlot]=1;
        static bool reported=false;
        if(!reported){
          std::puts("[FO2 WATER CUBE] WorldWater flat reflection RGB disabled (s3); underwater cube (s2) and blend alpha retained");
          reported=true;
        }
      }
      if(!d.ps->waterVariant){auto shader=std::make_shared<Shader>(*d.ps);shader->gpu.reset();shader->materialVariant.reset();shader->waterVariant.reset();
        shader->source=waterNormalSource(d.ps->source);shader->hash=shaderHash(shader->source.data(),shader->source.size());d.ps->waterVariant=shader;}
    }
    static unsigned logged=0;
    if(logged<8&&fo2MetalRaceActive()&&(debugMode()==DebugView::SSR||debugMode()==DebugView::SSRMask)&&vp.width>512&&d.color->width==vp.width){
      ++logged;std::printf("[FO2 WATER STATE] accepted=%d basis=%d viewport=%ux%u depth=%d/write=%d blend=%d/%d/%d alpha=%u stencil=%d\n",
        int(accepted),int(d.waterBasisValid),vp.width,vp.height,int(r.depthOn),int(r.depthWrite),int(r.blendOn),int(r.src),int(r.dst),unsigned(rs[D3DRS_ALPHATESTENABLE]),int(r.stencilOn));
    }
  }
  if(d.captureMaterial)d.physicalWaterAsset=fo2WaterPhysicalAsset();
  int rayOnly=metalRayOnly?metalRayOnly:fo2OffcameraRayOnlyDraw();
  d.rayOnly=rayOnly!=0;d.rayOnlyDetached=rayOnly==2;
  return d;
}
#endif
// Opt-in trace of lower-left HUD vertices: diagnose the original fade state
// without imposing a replacement timeout or changing game logic.
static void traceHudDraw(const State &state, const Draw &draw) {
  static const char *path = std::getenv("FO2_HUD_TRACE");
  if (!path || !*path)
    return;
  auto frame = presentCount.load();
  if (frame % 30)
    return;
  static FILE *file = std::fopen(path, "w");
  if (!file)
    return;
  static uint32_t last = UINT32_MAX, records = 0;
  if (last != frame) {
    last = frame;
    records = 0;
  }
  if (records >= 64)
    return;
  bool rhw = false;
  int position = -1, color = -1;
  for (auto input : draw.vs->inputs) {
    if ((input[1] == D3DDECLUSAGE_POSITION ||
         input[1] == D3DDECLUSAGE_POSITIONT) &&
        !input[2]) {
      position = input[0];
      rhw = input[1] == D3DDECLUSAGE_POSITIONT;
    }
    if (input[1] == D3DDECLUSAGE_COLOR && !input[2])
      color = input[0];
  }
  if (position < 0)
    return;
  if (!rhw) {
    auto w = state.vsF.data() + 12;
    if (!state.vs ||
        std::fabs(w[0]) + std::fabs(w[1]) + std::fabs(w[2]) > 1e-6f)
      return;
  }
  const Attribute *pa = nullptr, *ca = nullptr;
  for (auto &a : draw.attributes) {
    if (a.slot == unsigned(position))
      pa = &a;
    if (a.slot == unsigned(color))
      ca = &a;
  }
  if (!pa || (ca && pa->stream != ca->stream) || !draw.streams[pa->stream] ||
      (pa->type != Element::Float3 && pa->type != Element::Float4) ||
      (ca && ca->type != Element::Color && ca->type != Element::Float4))
    return;
  auto &bytes = draw.streams[pa->stream]->bytes;
  unsigned samples = 0;
  float lo = 1e9f, hi = -1e9f, px0 = 1e9f, px1 = -1e9f, py0 = 1e9f, py1 = -1e9f;
  auto &vp = state.viewport;
  for (unsigned i = 0; i < std::min(draw.count, 4096u); ++i) {
    int64_t vertex = int64_t(draw.vertexStart) + i;
    if (draw.indices) {
      uint32_t n = 0;
      auto offset = (uint64_t(draw.indexStart) + i) * draw.indexSize;
      if (offset + draw.indexSize > draw.indices->bytes.size())
        break;
      std::memcpy(&n, draw.indices->bytes.data() + offset, draw.indexSize);
      vertex = int64_t(n) + draw.baseVertex;
    }
    if (vertex < 0)
      continue;
    auto offset = uint64_t(draw.offsets[pa->stream]) +
                  uint64_t(vertex) * draw.strides[pa->stream];
    unsigned size = pa->type == Element::Float4 ? 16 : 12,
             colorSize = ca ? (ca->type == Element::Color ? 4 : 16) : 0;
    if (offset + pa->offset + size > bytes.size() ||
        (ca && offset + ca->offset + colorSize > bytes.size()))
      continue;
    float p[4] = {0, 0, 0, 1};
    std::memcpy(p, bytes.data() + offset + pa->offset, size);
    float x = p[0], y = p[1];
    if (!rhw) {
      float clip[4]{};
      for (unsigned row = 0; row < 4; ++row)
        for (unsigned col = 0; col < 4; ++col)
          clip[row] += state.vsF[row * 4 + col] * p[col];
      if (std::fabs(clip[3]) < 1e-10f)
        continue;
      x = vp.x + (clip[0] / clip[3] + 1) * 0.5f * vp.width;
      y = vp.y + (1 - clip[1] / clip[3]) * 0.5f * vp.height;
    }
    if (x < vp.x || x > vp.x + vp.width * 0.45f ||
        y < vp.y + vp.height * 0.7f || y > vp.y + vp.height + 2)
      continue;
    float alpha = 1;
    if (ca && ca->type == Element::Color)
      alpha = bytes[offset + ca->offset + 3] / 255.0f;
    else if (ca)
      std::memcpy(&alpha, bytes.data() + offset + ca->offset + 12, 4);
    lo = std::min(lo, alpha);
    hi = std::max(hi, alpha);
    px0 = std::min(px0, x);
    px1 = std::max(px1, x);
    py0 = std::min(py0, y);
    py1 = std::max(py1, y);
    ++samples;
  }
  if (!samples)
    return;
  ++records;
  auto texture = draw.textures[0];
  std::fprintf(file,
               "frame=%u vs=%llu ps=%llu roi=[%.1f %.1f %.1f %.1f] vertices=%u "
               "alpha=[%.6g %.6g] blend=%u src=%u dst=%u texture=%p/%ux%u "
               "alphaOp=%u vconst=[",
               frame, (unsigned long long)draw.vs->hash,
               (unsigned long long)draw.ps->hash, px0, py0, px1, py1, samples,
               lo, hi, unsigned(draw.raster.blendOn), unsigned(draw.raster.src),
               unsigned(draw.raster.dst), texture.get(),
               texture ? texture->width : 0, texture ? texture->height : 0,
               state.tss[0][D3DTSS_ALPHAOP]);
  for (unsigned i = 0; i < 32; ++i)
    std::fprintf(file, "%s%.6g", i ? " " : "", state.vsF[i]);
  std::fprintf(file, "] pconst=[");
  for (size_t i = 0; i < std::min<size_t>(32, draw.psConstants.size() / 4);
       ++i) {
    float value;
    std::memcpy(&value, draw.psConstants.data() + i * 4, 4);
    std::fprintf(file, "%s%.6g", i ? " " : "", value);
  }
  std::fprintf(file, "]\n");
  std::fflush(file);
  static std::set<uint64_t> saved;
  std::filesystem::path folder =
      std::filesystem::path(path).parent_path() / "hud-shaders";
  for (auto shader : {draw.vs, draw.ps})
    if (saved.insert(shader->hash).second) {
      std::filesystem::create_directories(folder);
      std::ofstream(folder / (std::to_string(shader->hash) + ".metal"))
          << shader->source;
    }
}

static void captureParticleStrip(const State &state, const uint8_t *before,
                                 const Bytes &after, size_t changed) {
  static const char *directory = std::getenv("FO2_PARTICLE_CAPTURE");
  static unsigned saved = 0;
  if (!directory || !*directory || (!changed && saved >= 4) || saved >= 16 ||
      after.size() > (256u << 10)) return;
  std::filesystem::create_directories(directory);
  auto prefix = std::filesystem::path(directory) /
      ("strip-" + std::to_string(presentCount.load()) + "-" + std::to_string(saved++));
  for (bool repaired : {false, true}) {
    std::ofstream file(prefix.string() + (repaired ? "-after.bin" : "-before.bin"),
                       std::ios::binary);
    file.write(reinterpret_cast<const char *>(repaired ? after.data() : before),
               after.size());
  }
  std::ofstream metadata(prefix.string() + ".txt");
  metadata.precision(9);
  // Guest lock flags are needed only for a requested diagnostic dump.
  const auto& buffer=*state.streams[0];
  metadata << "buffer_size=" << buffer.data->bytes.size()
           << "\ndiscards=" << buffer.discards << '\n';
  metadata << "stride=24\nvertices=" << after.size() / 24
           << "\nchanged=" << changed << "\nvs_f0_3=";
  for (unsigned i = 0; i < 16; ++i) metadata << ' ' << state.vsF[i];
  metadata << '\n';
  if (auto vs = state.vs.get()) {
    std::ofstream shader(prefix.string() + "-vs.bin", std::ios::binary);
    shader.write(reinterpret_cast<const char *>(vs->bytecode.data()), vs->bytecode.size());
  }
}
static std::shared_ptr<Buffer> particleStream(const State& source,bool strip,
                                               uint32_t start,uint32_t count,bool indexed) {
  const DrawState& state=source;
  std::shared_ptr<Buffer> particleSnapshot;
  if (state.vertexProgram && state.strides[0] == 24) {
    const auto& vb=state.vertices[0];
    if (vb.data && vb.dynamic && vb.data->bytes.size() >= (512u << 10)) {
      ++particleCounters.candidates;
      if (indexed) ++particleCounters.indexed;
      auto c = source.materials().clip() + 12;
      if (std::fabs(c[0]) + std::fabs(c[1]) + std::fabs(c[2]) < 1e-6f)
        ++particleCounters.flat;
    }
  }
  static const bool repair = [] {
    auto e = std::getenv("FO2_PARTICLE_FIX");
    return !(e && e[0] == '0');
  }();
  if (repair && !indexed && strip && state.vertexProgram &&
      state.strides[0] == 24) {
    const auto& vb=state.vertices[0];
    auto c = source.materials().clip() + 12;
    if (vb.data && vb.dynamic &&
        vb.data->bytes.size() >= (512u << 10) &&
        std::fabs(c[0]) + std::fabs(c[1]) + std::fabs(c[2]) >= 1e-6f) {
      size_t offset = uint64_t(state.offsets[0]) + uint64_t(start) * 24,
             bytes = uint64_t(count) * 24;
      if (offset <= vb.data->bytes.size() &&
          bytes <= vb.data->bytes.size() - offset) {
        static const float jump = [] {
          auto e = std::getenv("FO2_PARTICLE_JUMP");
          return e ? std::atof(e) : 4.0;
        }();
        const auto* original=vb.data->bytes.data()+offset;
        auto snapshot=[&] {
          particleSnapshot=std::make_shared<Buffer>();
          particleSnapshot->transient=true;
          particleSnapshot->bytes.assign(original,original+bytes);
          return particleSnapshot->bytes.data();
        };
        ++particleCounters.strips;
        const size_t changed=repairParticleStrip(original,bytes/24,jump,snapshot);
        if (changed) { ++particleCounters.corrected; particleCounters.vertices += changed; }
        static const bool capture=std::getenv("FO2_PARTICLE_CAPTURE")!=nullptr;
        if (capture) {
          if (!particleSnapshot) snapshot();
          captureParticleStrip(source,original,particleSnapshot->bytes,changed);
        }
        if (auto* stats=geometryMetrics()) {
          stats->strip+=bytes;
          if (particleSnapshot) stats->repair+=bytes;
        }
      }
    }
  }
  return particleSnapshot;
}

static void logRejectedDraw(const DrawState& state,const char* reason,unsigned group,bool indexed) {
  const auto& r=state.pipeline.raster;
  unsigned flags=r.depthOn | (r.depthWrite<<1) | (r.blendOn<<2) |
      (state.pipeline.alphaTest()<<3) | (r.stencilOn<<4) | (indexed<<5);
  fo2scene::strict::window.reject(presentCount.load(),reason,group,state.strides[0],
      state.vertexProgram.hash,state.pixelProgram.hash,flags);
}

#include "scene_water.inc"

static bool drawMaterialBatch(RenderContext& device,const fo2scene::MaterialBatch& batch) {
  const DrawState& state=device.state;
  const auto& params=device.state.materials();
  const bool strict=strictRace();
  auto reject=[&](const char* reason) {
    if (strict) logRejectedDraw(state,reason,unsigned(batch.program),batch.indexed);
    // Consumed even when omitted. Returning false would replay the device draw.
    return strict;
  };
  if (state.rates[0].nonDefault) return reject("instanced");
  using Pass=fo2scene::VehiclePass;
  const auto& routes=fo2scene::materialRoutes();
  Draw d;
  state.bindTargets(d);
  if (!d.color) return reject("color-target");
  state.bindRaster(d);
  using O=fo2scene::Overlay;
  using G=fo2scene::GroupProgram;
  using Sprite=fo2scene::Sprite;
  using Lit=fo2scene::LitMaterial;
  struct Selection {
    Sprite sprite=Sprite::None;
    Lit lit=Lit::None;
    Pass pass=Pass::None;
    O screen=O::None;
    bool water=false;
    bool empty() const { return !water && sprite==Sprite::None && lit==Lit::None && pass==Pass::None && screen==O::None; }
  };
  auto identify=[&] {
    Selection id;
    if (state.vertexProgram.hash==0x5c031aebd2289a26ull &&
        worldWaterBytecode(state.pixelProgram.hash,state.pixelProgram.bytes) && sceneWater(state)) {
      id.water=true;
      return id;
    }
    if (routes.sprites) id.sprite=sceneSprite(state,params.clip());
    if (routes.lit) id.lit=sceneLitMaterial(state);
    if (id.empty()) id.pass=sceneVehiclePass(state,batch,d);
    if (id.empty() && routes.overlays && (batch.indexed || state.strides[0]==24))
      id.screen=sceneOverlay(state,params.clip(),d);
    return id;
  };
  Selection selected;
  auto overlayPass=[&](O kind) {
    if (routes.overlays && (batch.indexed || state.strides[0]==24))
      selected.screen=sceneOverlay(state,params.clip(),d,kind);
  };
  auto vehiclePass=[&](Pass kind) {
    selected.pass=sceneVehiclePass(state,batch,d,kind);
  };
  switch (batch.program) {
    case G::DefaultStatic:
      overlayPass(O::Modulate);
      if (selected.empty() && routes.sprites) selected.sprite=sceneSprite(state,params.clip(),Sprite::Modulate);
      break;
    case G::Color: overlayPass(O::Color); break;
    case G::Masked: overlayPass(O::Masked); break;
    case G::Flare: overlayPass(O::Flare); break;
    case G::Visibility: overlayPass(O::Visibility); break;
    case G::AlphaVisibility: overlayPass(O::AlphaVisibility); break;
    case G::Filter: overlayPass(O::Filter); break;
    case G::Tinted2x:
      if (routes.sprites) selected.sprite=sceneSprite(state,params.clip(),Sprite::Tinted2x);
      break;
    case G::Static2x:
    case G::Modulate:
      if (routes.sprites) selected.sprite=sceneSprite(state,params.clip(),
          batch.program==G::Static2x ? Sprite::Static2x : Sprite::Modulate);
      break;
    case G::Water: selected.water=sceneWater(state); break;
    case G::Texture: if (routes.lit) selected.lit=sceneLitMaterial(state,Lit::Texture); break;
    case G::Sheared: if (routes.lit) selected.lit=sceneLitMaterial(state,Lit::Sheared); break;
    case G::Diffuse: if (routes.lit) selected.lit=sceneLitMaterial(state,Lit::Diffuse); break;
    case G::Specular: if (routes.lit) selected.lit=sceneLitMaterial(state,Lit::Specular); break;
    case G::Lamp: if (routes.lit) selected.lit=sceneLitMaterial(state,Lit::Lamp); break;
    case G::Directional: if (routes.lit) selected.lit=sceneLitMaterial(state,Lit::Directional); break;
    case G::FadedPaint: vehiclePass(Pass::FadedPaint); break;
    case G::Scaled: if (routes.lit) selected.lit=sceneLitMaterial(state,Lit::Scaled); break;
    case G::Driver: if (routes.lit) selected.lit=sceneLitMaterial(state,Lit::Driver); break;
    case G::Glass: vehiclePass(Pass::Glass); break;
    case G::Window: vehiclePass(Pass::Window); break;
    case G::LitWindow: if (routes.lit) selected.lit=sceneLitMaterial(state,Lit::Window); break;
    case G::DriverMask: vehiclePass(Pass::DriverMask); break;
    case G::ShadowMask: vehiclePass(Pass::ShadowMask); break;
    case G::ShadowProjection: vehiclePass(Pass::ShadowProjection); break;
    case G::Unknown: break;
  }
  const bool fromGroup=!selected.empty();
  if (!fromGroup && strict)
    return reject(batch.program==G::Unknown ? "unknown-program" : "program-state");
  if (!fromGroup) selected=identify();
  if (selected.empty()) return reject("unidentified");
  const auto [sprite,lit,pass,screen,water]=selected;
  if (fromGroup && fo2scene::coverage::inventory()) {
    // Comparison mode is diagnostic only. Normal grouped draws use no bytecode IDs.
    const auto reference=identify();
    if (reference.sprite!=sprite || reference.lit!=lit || reference.pass!=pass || reference.screen!=screen || reference.water!=water)
      ++particleCounters.programMismatches;
  }
  const bool mask=pass==Pass::ShadowMask || pass==Pass::DriverMask;
  if (!d.depth && !mask && screen==O::None) return reject("depth-target");
  if (fo2scene::skip()==fo2scene::Skip::Adapter && fo2MetalRaceActive()) return true;
  auto inputs=water ? fo2scene::waterInputs : screen!=O::None ? materialInputs(screen) :
              pass!=Pass::None ? materialInputs(pass) :
              lit!=fo2scene::LitMaterial::None ? materialInputs(lit) : materialInputs(sprite);
  if (!bindMaterialInputs(state,d,inputs)) {
    if (strict && fo2scene::coverage::inventory()) {
      static unsigned reports=0;
      if (reports++<16) for (unsigned i=0;i<4;++i) if (inputs.sampled&(1u<<i)) {
        const auto& t=state.sampled[i];
        const auto& image=t.image;
        std::fprintf(stderr,"[FO2 INPUT] frame=%u group=%u slot=%u size=%ux%u faces=%u cube=%d rt=%d depth=%d alias=%d unresolved=%d\n",
            unsigned(presentCount),unsigned(batch.program),i,image ? unsigned(image->width) : 0,
            image ? unsigned(image->height) : 0,image ? unsigned(image->faces) : 0,int(bool(inputs.cubes&(1u<<i))),
            int(t.renderTarget),int(t.depthStencil || (image && image->depth)),int(t.aliases(d.color)),int(t.unresolved));
      }
    }
    return reject("texture-input");
  }
  fo2scene::coverage::Timer timer(fo2scene::coverage::window.native);
  d.captureMaterial=!mask && screen==O::None;
  d.origin=Draw::Origin::Scene;
  d.streamKind=screen!=O::None ? Draw::StreamKind::Overlay :
      sprite!=fo2scene::Sprite::None ? Draw::StreamKind::Sprites : Draw::StreamKind::Other;
  auto geometry=state.materialGeometry(batch.indexed);
  if (!geometry.vertices || (batch.indexed && !geometry.indices)) return reject("missing-geometry");
  bool rebased=false;
  if (sprite!=fo2scene::Sprite::None) {
    auto repaired=particleStream(device.state,batch.strip,batch.start,batch.count(),batch.indexed);
    if (repaired) {
      geometry.vertices=std::move(repaired);
      geometry.offset=0;
      rebased=true;
    }
  }
  if (!geometry.bind(d,batch,rebased)) return reject("geometry-range");
  if (water) bindWater(d,params.water());
  else if (screen!=O::None) {
    switch (screen) {
      case O::Modulate:
        d.attributes={{0,0,0,Element::Float3},{2,0,12,Element::Color},{3,0,16,Element::Float2}};
        bindSprite(d,Sprite::Modulate,params.sprite(Sprite::Modulate));
        identifyHud(state,d,params.clip(),true);
        break;
      case O::Color: bindOverlay<O::Color>(d,params.overlay(screen)); break;
      case O::Masked: bindOverlay<O::Masked>(d,params.overlay(screen)); break;
      case O::Flare: bindOverlay<O::Flare>(d,params.overlay(screen)); break;
      case O::AlphaVisibility: bindOverlay<O::AlphaVisibility>(d,params.overlay(screen)); break;
      case O::Visibility: bindOverlay<O::Visibility>(d,params.overlay(screen)); break;
      case O::Filter: bindOverlay<O::Filter>(d,params.overlay(screen)); break;
      case O::None: return reject("overlay");
    }
  } else if (pass==Pass::Glass) vehiclePass::glass(d,params.vehicle(fo2render::VehicleSurface::Glass));
  else if (pass==Pass::Window) vehiclePass::window(d,params.vehicle(fo2render::VehicleSurface::Window));
  else if (pass==Pass::DriverMask) vehiclePass::driverMask(d,params.driver(),params.driverIntensity());
  else if (pass==Pass::FadedPaint) vehiclePass::fadedPaint(d,params.vehicle(fo2render::VehicleSurface::FadedPaint),params.modulation());
  else if (pass==Pass::ShadowMask) vehiclePass::mask(d,params.mask());
  else if (pass==Pass::ShadowProjection) vehiclePass::projection(d,params.projection(),params.weight());
  else if (lit!=fo2scene::LitMaterial::None) {
    d.attributes={{0,0,0,Element::Float3},{1,0,12,Element::Float3},{3,0,24,Element::Float2}};
    bindLighting(d,lit,params);
  } else {
    d.attributes={{0,0,0,Element::Float3},{2,0,12,Element::Color},{3,0,16,Element::Float2}};
    bindSprite(d,sprite,params.sprite(sprite));
  }
  if (d.ps->samplerMask!=inputs.sampled || d.ps->cubeSamplerMask!=inputs.cubes) return reject("sampler-mask");
  if (debugMode()!=DebugView::Off) d.debugProjection=extractDebugProjection(params.clip(d.vs->driverSkin));
  bool ssr=debugMode()==DebugView::SSR || debugMode()==DebugView::SSRMask;
  device.renderer->setDebugCapture(debugMode()!=DebugView::Off && fo2MetalRaceActive(),ssr,ssr && debugMaterials());
  if (screen!=O::None) traceHudDraw(device.state,d);
  device.renderer->draw(d);
  if (pass==Pass::FadedPaint && !particleCounters.fadedPaint && fo2scene::coverage::inventory()) {
    std::fprintf(stderr,"[FO2 FADE] frame=%u grouped=%d\n",unsigned(presentCount),int(fromGroup));
    if (const auto* capture=std::getenv("FO2_SCENE_RESET_CAPTURE"); capture && !std::strcmp(capture,"1"))
      screenshot.store(true);
  }
  if (fromGroup) {
    ++particleCounters.groupDraws;
    if (lit==Lit::Texture) ++particleCounters.textureDraws;
    if (screen!=O::None) ++particleCounters.groupScreen;
    if (lit==Lit::Diffuse) ++particleCounters.groupDiffuse;
    if (lit==Lit::Specular) ++particleCounters.groupSpecular;
    if (lit==Lit::Lamp) ++particleCounters.groupLamp;
    if (lit==Lit::Directional) ++particleCounters.groupDirectional;
    if (mask) ++particleCounters.groupMasks;
    if (pass==Pass::ShadowProjection) ++particleCounters.groupProjections;
    if (pass==Pass::Glass || pass==Pass::Window) ++particleCounters.groupGlass;
  } else {
    if (sprite!=Sprite::None) ++particleCounters.fallbackSprites;
    if (lit!=Lit::None) {
      if (!particleCounters.fallbackLit && fo2scene::coverage::inventory())
        std::fprintf(stderr,"[FO2 LIT FALLBACK] frame=%u kind=%u stride=%u group=%u\n",
            unsigned(presentCount),unsigned(lit),unsigned(state.strides[0]),unsigned(batch.program));
      ++particleCounters.fallbackLit;
    }
    if (pass!=Pass::None) ++particleCounters.fallbackVehicle;
  }
  if (screen==O::Modulate && !d.textures[0]) ++particleCounters.unboundOverlays;
  if (water) ++particleCounters.waterDraws;
  else if (d.hudBoundary) ++particleCounters.hud;
  else if (screen==O::Visibility || screen==O::AlphaVisibility || screen==O::Filter) ++particleCounters.visibility;
  else if (screen!=O::None) ++particleCounters.overlays;
  else if (pass==Pass::Glass || pass==Pass::Window || lit==fo2scene::LitMaterial::Window) ++particleCounters.glass;
  else if (mask) ++particleCounters.shadowMasks;
  else if (pass==Pass::FadedPaint) ++particleCounters.fadedPaint;
  else if (lit==fo2scene::LitMaterial::Driver && state.pipeline.raster.blendOn) ++particleCounters.fadedDriver;
  else if (pass==Pass::ShadowProjection) ++particleCounters.projections;
  else if (lit==fo2scene::LitMaterial::Texture || lit==fo2scene::LitMaterial::Diffuse || lit==fo2scene::LitMaterial::Sheared || lit==fo2scene::LitMaterial::Scaled ||
           lit==fo2scene::LitMaterial::Directional) ++particleCounters.diffuse;
  else if (lit==fo2scene::LitMaterial::Specular) ++particleCounters.specular;
  else if (lit==fo2scene::LitMaterial::Lamp) ++particleCounters.lamps;
  else if (sprite==fo2scene::Sprite::Static2x || sprite==fo2scene::Sprite::Tinted2x) ++particleCounters.directStatic;
  else ++particleCounters.directSprites;
  return true;
}

// The front end has no race depth, temporal history or HUD boundary.
static bool drawFrontend(RenderContext& device,const DrawRange& range) {
  using P=fo2scene::FrontendPass;
  if (!fo2scene::live() || !fo2scene::materialRoutes().overlays || fo2MetalRaceActive() ||
      metalRayOnly || fo2OffcameraRayOnlyDraw()) return false;
  auto& params=device.state.materials();
  Draw d;
  auto pass=fo2scene::prepareFrontend(device.state,params.clip(),range,d);
  const bool inventory=fo2scene::coverage::inventory();
  switch (pass) {
  case P::None:
    if (inventory) ++frontendStats.other;
    return false;
  case P::Modulate:
    d.attributes={{0,0,0,Element::Float3},{2,0,12,Element::Color},{3,0,16,Element::Float2}};
    bindSprite(d,fo2scene::Sprite::Modulate,params.sprite(fo2scene::Sprite::Modulate));
    if (inventory) ++frontendStats.textured;
    break;
  case P::Color:
    bindOverlay<fo2scene::Overlay::Color>(d,params.overlay(fo2scene::Overlay::Color));
    if (inventory) ++frontendStats.color;
    break;
  case P::Flare:
    bindOverlay<fo2scene::Overlay::Flare>(d,params.overlay(fo2scene::Overlay::Flare));
    if (inventory) ++frontendStats.textured;
    break;
  case P::Masked:
    bindOverlay<fo2scene::Overlay::Masked>(d,params.overlay(fo2scene::Overlay::Masked));
    if (inventory) ++frontendStats.textured;
    break;
  case P::Glass:
    vehiclePass::glass(d,params.vehicle(fo2render::VehicleSurface::Glass));
    if (inventory) ++frontendStats.glass;
    break;
  case P::Paint:
    vehiclePass::fadedPaint(d,params.vehicle(fo2render::VehicleSurface::FadedPaint),params.modulation());
    if (inventory) ++frontendStats.paint;
    break;
  case P::Diffuse:
    d.attributes={{0,0,0,Element::Float3},{1,0,12,Element::Float3},{3,0,24,Element::Float2}};
    bindLighting(d,fo2scene::LitMaterial::Diffuse,params);
    if (inventory) ++frontendStats.diffuse;
    break;
  }
  if (pass==P::Color || pass==P::Modulate) traceHudDraw(device.state,d);
  device.renderer->setDebugCapture(false,false,false);
  device.renderer->draw(d);
  return true;
}

#ifdef FO2_NATIVE_ONLY
static HRESULT submitRange(RenderContext& context,const DrawRange& range) {
  const auto& state=context.state;
#else
HRESULT Device::draw(const DrawRange& range) {
#endif
  const bool indexed=range.indexed;
  if (fo2scene::skip() == fo2scene::Skip::Adapter && fo2MetalRaceActive()) return D3D_OK;
  if (!range.count)
    return D3D_OK;
  if (strictRace()) {
    logRejectedDraw(state,"device-draw",0,indexed);
    return D3D_OK;
  }
#ifdef FO2_NATIVE_ONLY
  if (drawFrontend(context,range)) return D3D_OK;
  // No translator is linked. Keep unknown non-race draws visible in diagnostics.
  logRejectedDraw(state,"frontend-draw",0,indexed);
  return D3D_OK;
#else
  if (drawFrontend(*this,range)) return D3D_OK;
  fo2scene::coverage::Timer coverageTimer(fo2scene::coverage::window.legacy);
  const auto start=range.start;
  auto particleSnapshot=particleStream(state,range.primitive==Primitive::TriangleStrip,start,range.count,indexed);
  auto d = prepare();
  d.count = range.count;
  d.baseVertex = range.base;
  if (indexed) {
    if (!d.indices)
      return D3DERR_INVALIDCALL;
    d.indexStart = start;
    if ((uint64_t(start) + d.count) * d.indexSize > d.indices->bytes.size())
      return D3DERR_INVALIDCALL;
  } else {
    d.indices.reset();
    d.vertexStart = particleSnapshot ? 0 : start;
    if (particleSnapshot) {
      d.streams[0] = particleSnapshot;
      d.offsets[0] = 0;
    }
  }
  d.primitive=range.primitive;
  if (range.fan) {
    const auto n=range.count-2;
    auto indices = std::make_shared<Buffer>();
    indices->bytes.resize(size_t(n) * 3 * 4);
    for (unsigned i = 0; i < n; ++i) {
      for (unsigned j = 0; j < 3; ++j) {
        uint32_t k = j == 0 ? 0 : i + j;
        uint32_t v = start + k;
        if (indexed) {
          if (d.indexSize == 2) {
            uint16_t z;
            std::memcpy(&z, d.indices->bytes.data() + (size_t(start) + k) * 2, 2);
            v = z;
          } else
            std::memcpy(&v, d.indices->bytes.data() + (size_t(start) + k) * 4, 4);
        }
        std::memcpy(indices->bytes.data() + (size_t(i) * 3 + j) * 4, &v, 4);
      }
    }
    d.indices = indices;
    d.indexSize = 4;
    d.indexStart = 0;
    d.count = n * 3;
    d.primitive = Primitive::Triangles;
  }
  // D3D9 ignores CCW stencil states for points and lines.
  if (d.primitive == Primitive::Points || d.primitive == Primitive::Lines ||
      d.primitive == Primitive::LineStrip)
    d.raster.twoSidedStencil = false;
  traceHudDraw(state, d);
  captureMaterial(d);
  renderer->setDebugCapture(debugMode()!=DebugView::Off && fo2MetalRaceActive(),debugMode()==DebugView::SSR||debugMode()==DebugView::SSRMask,
      (debugMode()==DebugView::SSR||debugMode()==DebugView::SSRMask)&&debugMaterials());
  renderer->draw(d);
  return D3D_OK;
#endif
}
#ifndef FO2_NATIVE_ONLY
HRESULT Device::DrawPrimitiveUP(D3DPRIMITIVETYPE t, UINT n, const void *data,
                                UINT stride) {
  DrawRange range;
  if (!fo2guest::drawRange(t,0,n,0,false,range) ||
      !fo2guest::inlineGeometry(range,stride,range.count,0)) return D3DERR_INVALIDCALL;
  return drawInline(range,data,nullptr);
}
#endif
#ifdef FO2_NATIVE_ONLY
static HRESULT submitInline(RenderContext& context,const DrawRange& range,const void* vertices,const void* indices) {
  auto& state=context.state;
#else
HRESULT Device::drawInline(const DrawRange& range,const void* vertices,const void* indices) {
#endif
  if (!vertices || (range.indexed && !indices)) return D3DERR_INVALIDCALL;
  auto snapshot=[](const void* source,uint32_t bytes) {
    auto buffer=std::make_shared<Buffer>();
    buffer->transient=true;
    buffer->bytes.resize(bytes);
    if (bytes) std::memcpy(buffer->bytes.data(),source,bytes);
    return buffer;
  };
  // Inline draws consume the bindings. Keep the owned native snapshots
  // alive in the Draw, and leave the corresponding guest slots unbound.
  auto vb=snapshot(vertices,range.vertexBytes);
  auto ib=range.indexed ? snapshot(indices,range.indexBytes) : nullptr;
  state.streamSlot(0,{},0,range.stride);
  state.vertices[0]={std::move(vb),false};
  if (range.indexed) {
    state.indexSlot({});
    state.indexBuffer=std::move(ib);
    state.indexBytes=range.indexBytes/range.count;
  }
  struct Unbind {
    State& state;
    bool indexed;
    ~Unbind() {
      state.streamSlot(0,{},0,0);
      if (indexed) state.indexSlot({});
    }
  } unbind{state,range.indexed};
#ifdef FO2_NATIVE_ONLY
  return submitRange(context,range);
#else
  return draw(range);
#endif
}
} // namespace fo2metal

namespace fo2guest::gfx {
HRESULT SurfaceHandle::LockRect(D3DLOCKED_RECT* out,const RECT* rect,DWORD flags) {
  return static_cast<fo2metal::Surface*>(this)->mapping.begin(out,rect,flags);
}
HRESULT SurfaceHandle::UnlockRect() {
  return static_cast<fo2metal::Surface*>(this)->mapping.finish();
}
HRESULT TextureHandle::lock(UINT f,UINT l,D3DLOCKED_RECT* out,const RECT* rect,DWORD flags) {
  if (auto* tex=dynamic_cast<fo2metal::Texture2D*>(this)) return tex->beginPixels(f,l,out,rect,flags);
  if (auto* cube=dynamic_cast<fo2metal::TextureCube*>(this)) return cube->beginPixels(f,l,out,rect,flags);
  return D3DERR_INVALIDCALL;
}
HRESULT TextureHandle::unlock(UINT f,UINT l) {
  if (auto* tex=dynamic_cast<fo2metal::Texture2D*>(this)) return tex->endPixels(f,l);
  if (auto* cube=dynamic_cast<fo2metal::TextureCube*>(this)) return cube->endPixels(f,l);
  return D3DERR_INVALIDCALL;
}
}
void backendSubmit(fo2render::CommandContext* raw,const fo2render::DrawPacket& packet,
                   const void* vertices,const void* indices) {
  using Route=fo2render::DrawPacket::Route;
  auto& context=*static_cast<fo2metal::RenderContext*>(raw);
  if (packet.route==Route::Material && fo2metal::drawMaterialBatch(context,packet.batch())) return;
  const auto range=packet.geometry();
#ifdef FO2_NATIVE_ONLY
  if (packet.route==Route::Inline) fo2metal::submitInline(context,range,vertices,indices);
  else fo2metal::submitRange(context,range);
#else
  auto* device=static_cast<fo2metal::Device*>(raw);
  if (packet.route==Route::Inline) device->drawInline(range,vertices,indices);
  else device->draw(range);
#endif
}
void backendPresent(fo2render::CommandContext* raw) {
  static_cast<fo2metal::Device*>(raw)->presentFrame();
}
void backendClear(fo2render::CommandContext* raw,const fo2render::ClearRegion& region,const fo2render::Scissor* rects) {
  static_cast<fo2metal::Device*>(raw)->clearRegion(region,rects);
}
// Immutable layout checks can run on the producer. Only the consumer
// reads mapping counters or accesses the actual pixel arrays.
bool backendCanCopyTexture(const BackendTexture* source,const BackendTexture* destination) {
  if (!source || !destination) return false;
  auto& a=*static_cast<const fo2metal::TextureData*>(source);
  auto& b=*static_cast<const fo2metal::TextureData*>(destination);
  return a.format==b.format && a.image->width==b.image->width &&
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
    return a.renderer && !b.guestDXT && (b.format==D3DFMT_A8R8G8B8 || b.format==D3DFMT_X8R8G8B8 ||
                                       b.format==D3DFMT_A8B8G8R8);
  if (a.format!=b.format || (b.guestDXT && (!a.guestDXT || a.guestDXT->format!=b.guestDXT->format)))
    return false;
  if (!fo2metal::compressed(a.format) && !b.guestDXT) return true;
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
  const bool blocks=fo2metal::compressed(a.format);
  copyRegion(a.raw[si],b.raw[di],a.pitch(src.level),b.pitch(dst.level),blocks ? 4 : 1,
             blocks ? (a.format==D3DFMT_DXT1 ? 8 : 16) : fo2metal::d3dFormatBytesPerPixel(a.format));
  b.upload(dst.face,dst.level);
  return true;
}
// Reservation touches only the device lifetime. The render thread fills
// the block at the exact position of Finish/Snapshot in the command stream.
BlockHandle* backendReserveBlock(DeviceHandle* device) {
  return new fo2metal::StateBlock(static_cast<fo2metal::Device*>(device));
}
fo2render::CommandContext* backendCommandContext(GraphicsObject* raw) {
  return dynamic_cast<fo2metal::Device*>(raw);
}
fo2render::StateSnapshot* backendSnapshot(GraphicsObject* raw) {
  auto* block=dynamic_cast<fo2metal::StateBlock*>(raw);
  return block ? &block->snapshot : nullptr;
}
// Packed materials leave shaders bound. Save only the contiguous texture
// slots and sampler keys selected by the material compiler.
struct fo2render::MaterialBindings {
  struct Slot {
    std::shared_ptr<fo2metal::TextureData> texture;
    std::array<DWORD,materialSamplerKeys> sampler;
  };
  std::vector<Slot> slots;
  std::shared_ptr<fo2metal::ShaderStorage> vertex,pixel;
};

fo2render::MaterialBindings* backendCreateMaterialBindings(unsigned slots,const std::vector<uint32_t>& vertex,
                                                         const std::vector<uint32_t>& pixel) {
  if (slots>16 || pixel.empty()) throw std::invalid_argument("Invalid material bindings");
  // The pack reader verified both token streams. Copy their bounded ranges
  // directly, without scanning for end tokens or allocating guest wrappers.
  auto make=[](const std::vector<uint32_t>& code,bool vs) {
    const auto* data=reinterpret_cast<const uint8_t*>(code.data());
    return std::make_shared<fo2metal::ShaderStorage>(fo2render::Bytes(data,data+code.size()*4),vs);
  };
  auto saved=std::make_unique<fo2render::MaterialBindings>();
  saved->slots.resize(slots);
  if (!vertex.empty()) saved->vertex=make(vertex,true);
  saved->pixel=make(pixel,false);
  return saved.release();
}
fo2render::ProgramPair backendMaterialPrograms(const fo2render::MaterialBindings* saved) {
  return {saved->vertex.get(),saved->pixel.get()};
}
bool backendVerifyMaterialPrograms(const fo2render::MaterialBindings* saved,const std::vector<uint32_t>& vertex,
                                   const std::vector<uint32_t>& pixel) {
  auto matches=[](const auto& owner,const auto& code,bool vs) {
    if (!owner) return vs && code.empty();
    return owner->vertex==vs && owner->bytecode.size()==code.size()*4 &&
           !std::memcmp(owner->bytecode.data(),code.data(),code.size()*4);
  };
  return matches(saved->vertex,vertex,true) && matches(saved->pixel,pixel,false);
}
void backendDestroyMaterialBindings(fo2render::MaterialBindings* saved) { delete saved; }
void backendMaterialBindings(fo2render::CommandContext* context,fo2render::MaterialBindings* saved,bool restore) {
  auto& state=static_cast<fo2metal::RenderContext*>(context)->state;
  for (unsigned i=0;i<saved->slots.size();++i) {
    auto& slot=saved->slots[i];
    if (!restore) {
      slot.texture=state.textures[i];
      std::copy_n(state.ss[i].begin()+1,slot.sampler.size(),slot.sampler.begin());
    } else {
      for (unsigned k=1;k<=slot.sampler.size();++k)
        if (state.ss[i][k]!=slot.sampler[k-1]) state.samplerValue(i,k,slot.sampler[k-1]);
      state.textureSlot(i,std::move(slot.texture));
    }
  }
}

void backendStateBlock(fo2render::CommandContext* device,fo2render::StateSnapshot* raw,
                       fo2render::BlockAction action,fo2render::StateScope scope) {
  using A=fo2render::BlockAction;
  auto* block=static_cast<fo2metal::RecordedState*>(raw);
  auto* d=block ? block->device : static_cast<fo2metal::RenderContext*>(device);
  switch (action) {
  case A::Begin:
    if (FAILED(d->beginRecording())) throw std::runtime_error("Nested state recording");
    break;
  case A::Finish:
    if (!d->recording) throw std::runtime_error("No active state recording");
    block->initialize(d->recordState,std::move(d->recordMask));
    d->recordState={};
    d->recording=false;
    break;
  case A::Snapshot:
    block->initialize(d->state,d->allMask(scope));
    break;
  case A::Capture: block->capture();break;
  case A::Apply: block->apply();break;
  }
}
bool backendReadBinding(const fo2render::CommandContext* context,const fo2render::StateRead& read,
                        BackendBinding& out) {
  using F=fo2render::StateField;
  const auto& s=static_cast<const fo2metal::RenderContext*>(context)->state;
  out={};
  switch (read.field) {
  case F::Texture:
    if (read.slot>=s.textures.size()) return false;
    out.texture=s.textures[read.slot];break;
  case F::Declaration: out.pipeline=s.declaration;break;
  case F::VertexProgram: out.pipeline=s.vs;break;
  case F::PixelProgram: out.pipeline=s.ps;break;
  case F::Indices: out.geometry=s.indices;break;
  case F::Stream:
    if (read.slot>=s.streams.size()) return false;
    out.geometry=s.streams[read.slot];
    out.offset=s.offsets[read.slot];
    out.stride=s.strides[read.slot];
    break;
  default: return false;
  }
  return true;
}

bool backendReadState(const fo2render::CommandContext* context,const fo2render::StateRead& read,void* out) {
  using F=fo2render::StateField;
  if (!out) return false;
  const auto& s=static_cast<const fo2metal::RenderContext*>(context)->state;
  const auto slot=read.slot,key=read.key;
  auto registers=[&](const auto& bank,unsigned width) {
    if (slot>bank.size()/width || read.count>bank.size()/width-slot) return false;
    std::memcpy(out,bank.data()+slot*width,read.count*width*4);
    return true;
  };
  switch (read.field) {
  case F::StreamRate:
    if (slot>=s.frequencies.size()) return false;
    std::memcpy(out,&s.frequencies[slot],4);break;
  case F::Material: std::memcpy(out,&s.material,sizeof s.material);break;
  case F::Transform: {
    auto it=s.transforms.find(key);
    if (it==s.transforms.end()) std::memset(out,0,sizeof(fo2render::TransformMatrix));
    else std::memcpy(out,&it->second,sizeof(fo2render::TransformMatrix));
    break;
  }
  case F::Viewport: std::memcpy(out,&s.viewport,sizeof s.viewport);break;
  case F::Scissor: std::memcpy(out,&s.scissor,sizeof s.scissor);break;
  case F::Raster:
    if (key>=s.rs.size()) return false;
    std::memcpy(out,&s.rs[key],4);break;
  case F::TextureStage:
    if (slot>=s.tss.size() || key>=s.tss[slot].size()) return false;
    std::memcpy(out,&s.tss[slot][key],4);break;
  case F::Sampler:
    if (slot>=s.ss.size() || key>=s.ss[slot].size()) return false;
    std::memcpy(out,&s.ss[slot][key],4);break;
  case F::VertexFormat: std::memcpy(out,&s.fvf,4);break;
  case F::VertexFloat: return registers(s.vsF,4);
  case F::PixelFloat: return registers(s.psF,4);
  case F::VertexInt: return registers(s.vsI,4);
  case F::PixelInt: return registers(s.psI,4);
  case F::VertexBool: return registers(s.vsB,1);
  case F::PixelBool: return registers(s.psB,1);
  default: return false;
  }
  return true;
}

AdapterHandle* backendCreateGuestAdapter() {
  return new fo2metal::Adapter();
}
DeviceHandle* backendWrapDevice(AdapterHandle* adapter,const D3DPRESENT_PARAMETERS& params,
                                   std::shared_ptr<fo2render::Renderer> renderer) {
  auto* guest=dynamic_cast<fo2metal::Adapter*>(adapter);
  if (!guest || !renderer) return nullptr;
  return new fo2metal::Device(guest,params,std::move(renderer));
}

uint32_t g_nfsScreenRotation = 0;
extern "C" {
unsigned long long g_nfs_call_count = 0;
void fo2MetalSetWindow(void *w) {
  fo2metal::hostWindow = w;
  if (w)
    fo2MetalPrepareWindow(w);
  else
    fo2MetalDestroyWindow();
}
void fo2MetalSetRenderSize(uint32_t w, uint32_t h) {
  fo2metal::renderWidth = w;
  fo2metal::renderHeight = h;
}
uint32_t getD3D9PresentCount() { return fo2metal::presentCount.load(); }
static thread_local bool gameThread = false;
void d3d9NoteGameThread() { gameThread = true; }
bool nfsIsGameThread() { return gameThread; }
static std::array<std::atomic<uint64_t>, 14> waitTimes{};
void nfsCsWait(uint32_t, uint64_t ns) { waitTimes[1] += ns; }
void nfsWaitAdd(int kind, uint64_t ns) {
  if (kind >= 0 && kind < 14)
    waitTimes[kind] += ns;
}
void nfsSetPaceOnGameThread(bool) {}
void nfsEmulatePace() {}
}
bool toggleD3D9FpsCounter() {
  return fo2metal::showFps = !fo2metal::showFps.load();
}
void requestD3D9Screenshot() { fo2metal::screenshot = true; }
void requestMetalDiagnosticMark(){
  using namespace fo2metal;
  auto mark=diagnosticMarks.request(presentCount.load(),diagnosticUnixMs(),diagnosticElapsedMs());
  if(mark)std::printf("[FO2 MARK] requested id=%llu frame=%u elapsed-ms=%.1f\n",(unsigned long long)mark->id,mark->requestedFrame,mark->requestedElapsedMs);
  else std::puts("[FO2 MARK] request coalesced: a capture is already pending");
}
std::shared_ptr<BackendPipelineResource> backendRetain(BackendPipelineResource* resource) {
  if (!resource) return nullptr;
  if (resource->field==fo2render::StateField::Declaration)
    return static_cast<fo2metal::DeclarationStorage*>(resource)->shared_from_this();
  return static_cast<fo2metal::ShaderStorage*>(resource)->shared_from_this();
}
GraphicsObject* backendAcquirePipeline(const std::shared_ptr<BackendPipelineResource>& storage) {
  using F=fo2render::StateField;
  if (!storage) return nullptr;
  if (storage->field==F::Declaration)
    return fo2metal::acquirePipeline<fo2metal::Declaration>(
        std::static_pointer_cast<fo2metal::DeclarationStorage>(storage));
  auto shader=std::static_pointer_cast<fo2metal::ShaderStorage>(storage);
  return storage->field==F::VertexProgram ? fo2metal::acquirePipeline<fo2metal::VertexShader>(shader)
                                         : fo2metal::acquirePipeline<fo2metal::PixelShader>(shader);
}
TextureHandle* backendAcquireTexture(const std::shared_ptr<BackendTexture>& storage) {
  return fo2metal::acquireTexture(std::static_pointer_cast<fo2metal::TextureData>(storage));
}
std::shared_ptr<BackendTexture> backendRetain(BackendTexture* resource) {
  return resource ? static_cast<fo2metal::TextureData*>(resource)->shared_from_this() : nullptr;
}
std::shared_ptr<BackendGeometry> backendRetain(BackendGeometry* resource) {
  return resource ? static_cast<fo2metal::BufferStorage*>(resource)->shared_from_this() : nullptr;
}
std::shared_ptr<BackendSurface> backendRetain(BackendSurface* resource) {
  return resource ? static_cast<fo2metal::SurfaceStorage*>(resource)->shared_from_this() : nullptr;
}
SurfaceHandle* backendAcquireSurface(const std::shared_ptr<BackendSurface>& storage) {
  SurfaceHandle* result=nullptr;
  fo2metal::outputSurface(std::static_pointer_cast<fo2metal::SurfaceStorage>(storage),&result);
  return result;
}
GraphicsObject* backendAcquireGeometry(const std::shared_ptr<BackendGeometry>& storage) {
  return fo2metal::acquireBuffer(std::static_pointer_cast<fo2metal::BufferStorage>(storage));
}

BackendGeometry* backendGeometry(GraphicsObject* object) {
  if (auto* vb=dynamic_cast<fo2metal::VertexBuffer*>(object)) return vb->storage.get();
  if (auto* ib=dynamic_cast<fo2metal::IndexBuffer*>(object)) return ib->storage.get();
  return nullptr;
}
std::shared_ptr<BackendGeometry> backendAllocateGeometry(uint32_t bytes,unsigned indexBytes,bool dynamic) {
  if (!bytes || (indexBytes && indexBytes!=2 && indexBytes!=4)) return {};
  const auto format=indexBytes==4 ? D3DFMT_INDEX32 : indexBytes==2 ? D3DFMT_INDEX16 : D3DFMT_VERTEXDATA;
  return std::make_shared<fo2metal::BufferStorage>(bytes,dynamic ? D3DUSAGE_DYNAMIC : 0,0,format,D3DPOOL_DEFAULT);
}
GraphicsObject* backendCreateGeometry(bool index,UINT bytes,DWORD usage,DWORD formatOrFVF,D3DPOOL pool) {
  if (!index) return new fo2metal::VertexBuffer(bytes,usage,formatOrFVF,D3DFMT_VERTEXDATA,pool);
  if (formatOrFVF!=D3DFMT_INDEX16 && formatOrFVF!=D3DFMT_INDEX32) return nullptr;
  return new fo2metal::IndexBuffer(bytes,usage,0,static_cast<D3DFORMAT>(formatOrFVF),pool);
}
template<class T,size_t N,class Source,size_t Registers>
static HRESULT writeConstants(std::array<T,N>& dst,UINT first,const Source* src,UINT count,
                              bool recording,std::bitset<Registers>& mask) {
  return fo2guest::ShaderRegisters::write(dst,first,src,count,recording ? &mask : nullptr)
      ? D3D_OK : D3DERR_INVALIDCALL;
}
HRESULT backendCreateVertexShader(const DWORD* p,VertexShaderHandle** out) {
  if (!out) return E_POINTER;
  *out=new fo2metal::VertexShader(p,true);
  return D3D_OK;
}
HRESULT backendCreatePixelShader(const DWORD* p,PixelShaderHandle** out) {
  if (!out) return E_POINTER;
  *out=new fo2metal::PixelShader(p,false);
  return D3D_OK;
}
HRESULT backendCreateDeclaration(const D3DVERTEXELEMENT9* p,DeclarationHandle** out) {
  if (!out) return E_POINTER;
  *out=new fo2metal::Declaration(p);
  return D3D_OK;
}
BackendPipelineResource* backendPipelineResource(GraphicsObject* object) {
  if (auto* v=dynamic_cast<fo2metal::VertexShader*>(object)) return v->storage.get();
  if (auto* p=dynamic_cast<fo2metal::PixelShader*>(object)) return p->storage.get();
  if (auto* d=dynamic_cast<fo2metal::Declaration*>(object)) return d->storage.get();
  return nullptr;
}
static HRESULT bindPipelineResource(fo2metal::RenderContext* d,fo2render::StateField field,
                                    BackendPipelineResource* resource) {
  using F=fo2render::StateField;
  if (resource && resource->field!=field) return D3DERR_INVALIDCALL;
  if (field==F::Declaration)
    return d->declarationValue(static_cast<fo2metal::DeclarationStorage*>(resource));
  auto* program=static_cast<fo2metal::ShaderStorage*>(resource);
  auto storage=program ? program->shared_from_this() : nullptr;
  if (field==F::VertexProgram) {
    d->target().vertexSlot(std::move(storage));
    if (d->recording) d->recordMask.vs=true;
  } else {
    d->target().pixelSlot(std::move(storage));
    if (d->recording) d->recordMask.ps=true;
  }
  return D3D_OK;
}
BackendSurface* backendSurface(GraphicsObject* object) {
  auto* surface=dynamic_cast<fo2metal::Surface*>(object);
  return surface ? surface->storage.get() : nullptr;
}
static HRESULT bindSurfaceStorage(fo2metal::RenderContext* d,bool depth,uint32_t slot,BackendSurface* resource) {
  if (slot) return D3DERR_INVALIDCALL;
  auto& state=d->state;
  auto* storage=static_cast<fo2metal::SurfaceStorage*>(resource);
  state.surfaceSlot(depth,storage ? storage->shared_from_this() : nullptr);
  if (!depth && storage)
    state.viewport={0,0,storage->view->width,storage->view->height,0,1};
  return D3D_OK;
}
BackendTexture* backendTexture(GraphicsObject* object) {
  if (auto* t=dynamic_cast<fo2metal::Texture2D*>(object)) return t->data.get();
  if (auto* t=dynamic_cast<fo2metal::TextureCube*>(object)) return t->data.get();
  return nullptr;
}
static HRESULT bindTextureStorage(fo2metal::RenderContext* d,uint32_t slot,BackendTexture* texture) {
  if (slot>=d->state.textures.size()) return D3DERR_INVALIDCALL;
  auto* storage=static_cast<fo2metal::TextureData*>(texture);
  d->target().textureSlot(slot,storage ? storage->shared_from_this() : nullptr);
  if (d->recording) d->recordMask.textures[slot]=true;
  return D3D_OK;
}
static HRESULT bindGeometry(fo2metal::RenderContext* d,BackendGeometry* resource,bool index,
                            uint32_t slot=0,uint32_t offset=0,uint32_t stride=0) {
  if (slot>=16 || (resource && bool(resource->indexBytes)!=index)) return D3DERR_INVALIDCALL;
  // The FIFO keeps the guest reference alive through this command. From
  // here on the state holds its own reference to the storage only.
  std::shared_ptr<fo2metal::BufferStorage> storage;
  if (resource) storage=static_cast<fo2metal::BufferStorage*>(resource)->shared_from_this();
  if (index) {
    d->target().indexSlot(std::move(storage));
    if (d->recording) d->recordMask.indices=true;
  } else {
    d->target().streamSlot(slot,std::move(storage),offset,stride);
    if (d->recording) d->recordMask.streams[slot]=true;
  }
  return D3D_OK;
}
static HRESULT setStreamRate(fo2metal::RenderContext* d,UINT n,UINT f) {
  if (n>=16) return D3DERR_INVALIDCALL;
  d->target().streamRate(n,f);
  if (d->recording) d->recordMask.frequencies[n]=true;
  return D3D_OK;
}
static HRESULT setRasterState(fo2metal::RenderContext* d,uint32_t key,DWORD value) {
  if (key>=d->state.rs.size()) return D3DERR_INVALIDCALL;
  d->target().renderValue(key,value);
  if (d->recording) d->recordMask.rs[key]=true;
  return D3D_OK;
}
static HRESULT setSamplerState(fo2metal::RenderContext* d,uint32_t slot,uint32_t key,DWORD value) {
  if (slot>=d->state.ss.size() || key>=d->state.ss[slot].size()) return D3DERR_INVALIDCALL;
  d->target().samplerValue(slot,key,value);
  if (d->recording) d->recordMask.ss[slot][key]=true;
  return D3D_OK;
}
// The lifted evaluator still computes animated values. Consume its material
// writes directly on the native context, without Device setters or recording.
void backendMaterialPass(fo2render::CommandContext* raw,fo2render::MaterialRun pass) {
  using F=fo2render::StateField;
  auto& context=*static_cast<fo2metal::RenderContext*>(raw);
  if (context.recording) throw std::logic_error("Material pass inside state recording");
  auto& state=context.state;
  for (unsigned i=0;i<pass.count;++i) {
    const auto& u=pass.fields[i];
    switch (u.field) {
    case F::VertexProgram: case F::PixelProgram: {
      auto* resource=static_cast<BackendPipelineResource*>(u.resource);
      if (resource && resource->field!=u.field) throw std::logic_error("Wrong material stage");
      auto* program=static_cast<fo2metal::ShaderStorage*>(resource);
      auto storage=program ? program->shared_from_this() : nullptr;
      if (u.field==F::VertexProgram) state.vertexSlot(std::move(storage));
      else state.pixelSlot(std::move(storage));
      break;
    }
    case F::Texture: {
      auto* texture=static_cast<fo2metal::TextureData*>(static_cast<BackendTexture*>(u.resource));
      state.textureSlot(u.slot,texture ? texture->shared_from_this() : nullptr);
      break;
    }
    case F::VertexFloat: case F::PixelFloat: {
      const bool vertex=u.field==F::VertexFloat;
      auto& shadow=vertex ? state.vsF : state.psF;
      std::memcpy(shadow.data()+4*u.slot,u.data,16*u.value);
      fo2guest::updateMaterial(state.properties,vertex,u.slot,static_cast<const float*>(u.data),u.value);
      break;
    }
    case F::Raster: state.renderValue(u.key,u.value); break;
    case F::Sampler: state.samplerValue(u.slot,u.key,u.value); break;
    default: throw std::logic_error("Invalid material field");
    }
  }
}

HRESULT fo2metal::RenderContext::apply(const StateUpdate& u) {
  using F=StateField;
  switch (u.field) {
  case F::ColorTarget: return bindSurfaceStorage(this,false,u.slot,static_cast<BackendSurface*>(u.resource));
  case F::DepthTarget: return bindSurfaceStorage(this,true,0,static_cast<BackendSurface*>(u.resource));
  case F::Transform: return transformValue(u.key,readPayload<TransformMatrix>(u.data));
  case F::MultiplyTransform: return multiplyValue(u.key,readPayload<TransformMatrix>(u.data));
  case F::Viewport: return viewportValue(readPayload<Viewport>(u.data));
  case F::Material: return materialValue(readPayload<SurfaceMaterial>(u.data));
  case F::Raster: return setRasterState(this,u.key,u.value);
  case F::Texture: return bindTextureStorage(this,u.slot,static_cast<BackendTexture*>(u.resource));
  case F::TextureStage: return textureStage(u.slot,u.key,u.value);
  case F::Sampler: return setSamplerState(this,u.slot,u.key,u.value);
  case F::Scissor: return scissorValue(readPayload<Scissor>(u.data));
  case F::Declaration: case F::VertexProgram: case F::PixelProgram:
    return bindPipelineResource(this,u.field,static_cast<BackendPipelineResource*>(u.resource));
  case F::VertexFormat: return fvfValue(u.value);
  case F::Stream: return bindGeometry(this,static_cast<BackendGeometry*>(u.resource),false,u.slot,u.key,u.value);
  case F::StreamRate: return setStreamRate(this,u.slot,u.value);
  case F::Indices: return bindGeometry(this,static_cast<BackendGeometry*>(u.resource),true);
  case F::VertexFloat: case F::PixelFloat: {
    const bool vertex=u.field==F::VertexFloat;
    auto* data=static_cast<const float*>(u.data);
    auto& dst=target();
    auto result=writeConstants(vertex ? dst.vsF : dst.psF,u.slot,data,u.value,recording,
                               vertex ? recordMask.vf : recordMask.pf);
    if (SUCCEEDED(result)) fo2guest::updateMaterial(dst.properties,vertex,u.slot,data,u.value);
    return result;
  }
  case F::VertexInt: case F::PixelInt: {
    const bool vertex=u.field==F::VertexInt;
    return writeConstants(vertex ? target().vsI : target().psI,u.slot,static_cast<const int32_t*>(u.data),
                          u.value,recording,vertex ? recordMask.vi : recordMask.pi);
  }
  case F::VertexBool: case F::PixelBool: {
    const bool vertex=u.field==F::VertexBool;
    return writeConstants(vertex ? target().vsB : target().psB,u.slot,static_cast<const int32_t*>(u.data),
                          u.value,recording,vertex ? recordMask.vb : recordMask.pb);
  }
  case F::None: throw std::logic_error("Missing native state field");
  }
  return D3DERR_INVALIDCALL;
}

void backendApplyState(fo2render::CommandContext* context,const fo2render::StateUpdate& u) {
  static_cast<fo2metal::RenderContext*>(context)->apply(u);
}

fo2render::TexturePolicy backendTexturePolicy(DeviceHandle* device) {
  auto& r=static_cast<fo2metal::Device*>(device)->renderer;
  return r ? r->texturePolicy() : fo2render::TexturePolicy{};
}
HRESULT backendCreateTexture(DeviceHandle* device,UINT w,UINT h,UINT l,DWORD u,
                             D3DFORMAT f,D3DPOOL p,ImageHandle** out,TextureInit init) {
  if (!out) return E_POINTER;
  auto* d=static_cast<fo2metal::Device*>(device);
  *out=new fo2metal::Texture2D(std::make_shared<fo2metal::TextureData>(w,h,l,1,f,u,p,d->renderer,init));
  return D3D_OK;
}
HRESULT backendCreateCubeTexture(DeviceHandle* device,UINT w,UINT l,DWORD u,
                                 D3DFORMAT f,D3DPOOL p,CubeHandle** out) {
  if (!out) return E_POINTER;
  auto* d=static_cast<fo2metal::Device*>(device);
  *out=new fo2metal::TextureCube(std::make_shared<fo2metal::TextureData>(w,w,l,6,f,u,p,d->renderer));
  return D3D_OK;
}
fo2render::PixelTarget backendPixelTarget(GraphicsObject* object) {
  if (auto* t=dynamic_cast<fo2metal::Texture2D*>(object)) return {t->data,0,0};
  if (auto* s=dynamic_cast<fo2metal::Surface*>(object)) return {s->data,s->face,s->level};
  return {};
}
// Resource-side loading checks deliberately use no Renderer/Metal device.
// Exercise the same COM objects, pitch/face/mip addressing and lifetime paths
// as the cube textures immediately preceding the desktop loading crash.
int fo2CheckMetalMemoryCPU() {
  using namespace fo2metal;
  auto check = [](HRESULT hr) {
    if (FAILED(hr))
      throw std::runtime_error("CPU resource check HRESULT " +
                               std::to_string(uint32_t(hr)));
  };
  {
    const uint8_t source[] = {1, 2, 3, 99, 99, 4, 5, 6, 99, 99, 7, 8, 9};
    uint8_t destination[21];
    std::memset(destination, 0xa5, sizeof destination);
    copyUploadRows(destination, sizeof destination, 7, source, sizeof source,
                   5, 3, 3);
    for (unsigned i = 0; i < sizeof destination; ++i) {
      const uint8_t expected = i % 7 < 3 ? uint8_t(i / 7 * 3 + i % 7 + 1) : 0xa5;
      if (destination[i] != expected)
        throw std::runtime_error("Upload payload/padding boundary mismatch");
    }
    struct Invalid { uint64_t dstBytes; int64_t dstPitch;
                     uint64_t srcBytes, srcPitch; };
    for (auto bad : {Invalid{16, 7, 13, 5}, Invalid{21, 7, 12, 5},
                     Invalid{21, 2, 13, 5}, Invalid{21, -1, 13, 5},
                     Invalid{21, 7, 13, 2},
                     Invalid{21, 7, UINT64_MAX, UINT64_MAX}}) {
      std::memset(destination, 0xa5, sizeof destination);
      bool rejected = false;
      try {
        copyUploadRows(destination, bad.dstBytes, bad.dstPitch, source,
                       bad.srcBytes, bad.srcPitch, 3, 3);
      } catch (const std::runtime_error &) { rejected = true; }
      if (!rejected || !std::all_of(std::begin(destination), std::end(destination),
                                    [](uint8_t x) { return x == 0xa5; }))
        throw std::runtime_error("Invalid upload was not rejected before writing");
    }
    std::puts("[Metal check] CPU uploads: padded rows, truncated source/destination, "
              "invalid pitches and overflow rejection passed");
  }
  {
    // The index payload fits in the old arena tail but the vertex payload
    // forces growth. Reserving them separately invalidated the first pointer.
    for (unsigned initial : {32u, 64u, 128u}) {
      Bytes arena(initial, 0xa5), first(16, 0x13), second(192, 0x37);
      size_t used = initial - 16;
      unsigned allocations = 0, drains = 0;
      auto allocate = [&](size_t bytes) -> void * {
        ++allocations;
        if (used + bytes > arena.size()) {
          ++drains; used = 0;
          if (bytes > arena.size()) arena.resize(bytes * 2);
        }
        auto result = arena.data() + used; used += bytes; return result;
      };
      auto pair = copyPayloadPair(allocate, first.data(), first.size(),
                                  second.data(), second.size());
      if (allocations != 1 || drains != 1 ||
          std::memcmp(pair.first, first.data(), first.size()) ||
          std::memcmp(pair.second, second.data(), second.size()) ||
          (reinterpret_cast<uintptr_t>(pair.second) & 15))
        throw std::runtime_error("Paired command payload lost on arena growth");
      auto empty = copyPayloadPair(allocate, nullptr, 0, nullptr, 0);
      if (empty.first || empty.second || allocations != 1)
        throw std::runtime_error("Empty command payload allocated memory");
      bool rejected = false;
      try {
        copyPayloadPair(allocate, first.data(), SIZE_MAX, nullptr, 0);
      } catch (const std::runtime_error &) { rejected = true; }
      if (!rejected || allocations != 1)
        throw std::runtime_error("Command payload overflow reached allocator");
    }
    std::puts("[Metal check] CPU queue: paired index/vertex payloads survive "
              "arena rollover/growth; empty and overflow cases passed");
  }
  {
    auto data = std::make_shared<TextureData>(128, 128, 1, 1,
        D3DFMT_A8R8G8B8, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, nullptr);
    auto texture = adopt(new Texture2D(data));
    std::atomic<bool> start{false}, valid{true};
    auto queryAndRelease = [&] {
      while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
      for (unsigned i = 0; i < 20000; ++i) {
        SurfaceHandle *surface = nullptr;
        if (FAILED(texture->GetSurfaceLevel(0, &surface)) || !surface) {
          valid = false; return;
        }
        D3DSURFACE_DESC desc{};
        if (FAILED(surface->GetDesc(&desc)) || desc.Width != 128 ||
            desc.Height != 128) valid = false;
        surface->release();
      }
    };
    std::thread a(queryAndRelease), b(queryAndRelease);
    start.store(true, std::memory_order_release);
    a.join(); b.join();
    if (!valid) throw std::runtime_error("Concurrent surface query/release failed");
    std::puts("[Metal check] CPU surfaces: 40000 concurrent query/description/release cycles passed");
  }
  {
    auto data = std::make_shared<TextureData>(16, 16, 1, 1,
        D3DFMT_A8R8G8B8, 0, D3DPOOL_MANAGED, nullptr);
    auto *parent = new Texture2D(data);
    SurfaceHandle *child = nullptr;
    check(parent->GetSurfaceLevel(0, &child));
    parent->release();
    auto queried=adopt(acquireTexture(data));
    if (queried.get()!=parent)
      throw std::runtime_error("Surface lost live texture identity");
    queried.reset();
    child->release();
    if (data->wrapper || data.use_count()!=1)
      throw std::runtime_error("Retired texture wrapper retained by storage");
    auto recreated=adopt(acquireTexture(data));
    if (!recreated || textureData(recreated.get())!=data)
      throw std::runtime_error("Recreated texture lost storage");
    std::puts("[Metal check] CPU texture identity survives child ownership and wrapper recreation");
  }
  {
    auto data=std::make_shared<TextureData>(6,4,2,1,D3DFMT_A8,0,D3DPOOL_MANAGED,nullptr);
    auto texture=adopt(new Texture2D(data));
    uint8_t rows[]={1,2,3,99,4,5,6,99};
    const fo2render::PixelUpload upload{rows,sizeof rows,4,2,3};
    auto version=data->image->version;
    auto mip=backendPixelTarget(texture.get());
    mip.level=1;
    if (!mip.upload(upload) ||
        data->raw[1]!=Bytes{1,2,3,4,5,6} || data->image->rgba[1][23]!=6 ||
        data->image->version!=version+1)
      throw std::runtime_error("Direct mip upload failed");
    SurfaceHandle* raw=nullptr;
    check(texture->GetSurfaceLevel(1,&raw));
    auto surface=adopt(raw);
    rows[0]=42;
    auto view=backendPixelTarget(surface.get());
    if (!view.upload(upload) || data->raw[1][0]!=42 ||
        data->image->rgba[1][3]!=42 || data->image->version!=version+2)
      throw std::runtime_error("Direct surface upload failed");
    auto target=std::make_shared<TextureData>(6,4,2,1,D3DFMT_A8,0,D3DPOOL_MANAGED,nullptr);
    auto mismatch=adopt(new Texture2D(std::make_shared<TextureData>(6,4,1,1,D3DFMT_A8,0,D3DPOOL_MANAGED,nullptr)));
    auto prior=target->image->version;
    if (!backendCanCopyTexture(data.get(),target.get()) || backendCanCopyTexture(data.get(),mismatch->data.get()))
      throw std::runtime_error("Texture copy layout validation failed");
    check(backendCopyTexture(data.get(),target.get()) ? D3D_OK : D3DERR_INVALIDCALL);
    if (target->raw!=data->raw || target->image->rgba!=data->image->rgba || target->image->version!=prior+1)
      throw std::runtime_error("Texture copy lost mip contents or version");
    D3DLOCKED_RECT lock{};
    check(surface->LockRect(&lock,nullptr,D3DLOCK_READONLY));
    if (view.upload(upload) || mip.upload(upload))
      throw std::runtime_error("Queued upload overwrote a mapped mip");
    check(surface->UnlockRect());
    auto image=data->image;
    std::weak_ptr<PixelStorage> owner=view.storage;
    surface.reset();
    texture.reset();
    data.reset();
    mip={};
    rows[0]=17;
    uint8_t readback[8]={};
    if (!view.upload(upload) || !view.read(readback,sizeof readback,4) ||
        readback[0]!=17 || readback[3]!=0 || readback[6]!=6 ||
        image->rgba[1][3]!=17 || image->rgba[0][3]!=0)
      throw std::runtime_error("Retired surface mip or row padding corrupted");
    view={};
    if (!owner.expired()) throw std::runtime_error("Retired pixel storage retained");
    std::puts("[Metal check] CPU padded mip, mapped alias, retired surface and texture copy passed");
  }
  {
    auto levels=std::make_shared<TextureData>(32,32,6,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,nullptr);
    auto cube=std::make_shared<TextureData>(32,32,1,6,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,nullptr);
    if (backendCanCopyTexture(levels.get(),cube.get()))
      throw std::runtime_error("Texture copy accepted six mips as six faces");
    auto clone=std::make_shared<TextureData>(32,32,6,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,nullptr);
    for (auto& t:{levels,clone}) t->guestDXT=std::make_shared<CompressedTexture>(D3DFMT_DXT1,32,32,6,1);
    levels->guestDXT->bytes(0,5)[0]=73;
    check(backendCopyTexture(levels.get(),clone.get()) ? D3D_OK : D3DERR_INVALIDCALL);
    if (clone->guestDXT->bytes(0,5)[0]!=73 || clone->guestDXT==levels->guestDXT)
      throw std::runtime_error("Texture copy lost compressed mip bytes");
    auto src=std::make_shared<SurfaceStorage>(levels,0,2);
    auto dst=std::make_shared<SurfaceStorage>(clone,0,2);
    levels->guestDXT->bytes(0,2)[8]=31;
    levels->raw[2][4*4]=57;
    SurfaceTransfer part{SurfaceTransfer::Kind::Upload,false,{4,0,4,4},{0,4,4,4}};
    check(backendTransfer(part,src.get(),dst.get()) ? D3D_OK : D3DERR_INVALIDCALL);
    if (clone->guestDXT->bytes(0,2)[16]!=31 || clone->raw[2][4*32]!=57 ||
        clone->guestDXT->bytes(0,2)[0] || clone->raw[2][0])
      throw std::runtime_error("Partial DXT copy lost mip region");
    part.source[0]=1;
    if (backendCanTransfer(part,src.get(),dst.get()))
      throw std::runtime_error("Unaligned DXT region accepted");
    std::puts("[Metal check] CPU texture shape and full/partial DXT shadow copy passed");
  }
  {
    auto data=std::make_shared<TextureData>(4,4,1,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,nullptr);
    auto texture=adopt(new Texture2D(data));
    auto target=backendPixelTarget(texture.get());
    texture.reset();
    if (target.storage->uploadRGBA(0,4,4,data->raw[0].data(),63))
      throw std::runtime_error("Truncated decoded image accepted");
    fo2CheckMetalDXTUploadCPU(std::move(target));
    for (size_t i=0;i<64;i+=4)
      if (std::memcmp(data->image->rgba[0].data()+i,"\xff\x00\x00\xff",4))
        throw std::runtime_error("DXT1 red block upload failed");
    std::puts("[Metal check] CPU DXT1 upload survives guest retirement");
  }
  fo2CheckMetalBridgeResetCPU();
  unsigned levelsChecked = 0;
  for (unsigned repeat = 0; repeat < 8; ++repeat)
    for (auto format : {D3DFMT_A8R8G8B8, D3DFMT_A8, D3DFMT_R5G6B5,
                        D3DFMT_L8, D3DFMT_DXT1, D3DFMT_DXT5})
      for (unsigned levels : {1u, 0u}) {
        auto data = std::make_shared<TextureData>(128, 128, levels, 6, format,
                                                  0, D3DPOOL_MANAGED, nullptr);
        auto texture = adopt(new TextureCube(data));
        for (unsigned face = 0; face < 6; ++face)
          for (unsigned level = 0; level < data->image->levels; ++level) {
            D3DLOCKED_RECT lock{};
            check(texture->LockRect(D3DCUBEMAP_FACES(face), level, &lock,
                                    nullptr, D3DLOCK_DISCARD));
            if (unsigned(lock.Pitch) != data->pitch(level))
              throw std::runtime_error("CPU cube lock pitch mismatch");
            const uint8_t value = uint8_t(1 + repeat + face * 13 + level);
            for (unsigned row = 0; row < data->rows(level); ++row)
              std::memset(static_cast<uint8_t *>(lock.pBits) +
                              size_t(row) * lock.Pitch,
                          value, data->pitch(level));
            check(texture->UnlockRect(D3DCUBEMAP_FACES(face), level));
            const unsigned id = face * data->image->levels + level;
            if (!std::all_of(data->raw[id].begin(), data->raw[id].end(),
                             [&](uint8_t byte) { return byte == value; }))
              throw std::runtime_error("CPU cube face/mip storage mismatch");
            const auto &rgba = data->image->rgba[id];
            if (rgba.size() != size_t(data->width(level)) *
                                   data->height(level) * 4)
              throw std::runtime_error("CPU cube upload size mismatch");
            // Independent checks of alpha-only/luminance boundary pixels.
            for (size_t offset : {size_t(0), rgba.size() - 4}) {
              if (format == D3DFMT_A8 &&
                  (rgba[offset] || rgba[offset + 1] || rgba[offset + 2] ||
                   rgba[offset + 3] != value))
                throw std::runtime_error("CPU alpha cube boundary mismatch");
              if (format == D3DFMT_L8 &&
                  (rgba[offset] != value || rgba[offset + 1] != value ||
                   rgba[offset + 2] != value || rgba[offset + 3] != 255))
                throw std::runtime_error("CPU luminance cube boundary mismatch");
            }
            ++levelsChecked;
          }
        // Later face uploads must not overwrite earlier faces or mip levels.
        for (unsigned face = 0; face < 6; ++face)
          for (unsigned level = 0; level < data->image->levels; ++level) {
            const auto &raw = data->raw[face * data->image->levels + level];
            const uint8_t value = uint8_t(1 + repeat + face * 13 + level);
            if (!std::all_of(raw.begin(), raw.end(),
                             [&](uint8_t byte) { return byte == value; }))
              throw std::runtime_error("CPU cube upload crossed a face/mip boundary");
          }
        // A surface retains its container even after the caller drops it.
        SurfaceHandle *surfaceRaw = nullptr, *again = nullptr;
        check(texture->GetCubeMapSurface(D3DCUBEMAP_FACE_NEGATIVE_Z, 0, &surfaceRaw));
        auto surface = adopt(surfaceRaw);
        check(texture->GetCubeMapSurface(D3DCUBEMAP_FACE_NEGATIVE_Z, 0, &again));
        if (again != surfaceRaw)
          throw std::runtime_error("CPU cube surface identity changed");
        again->release();
        texture.reset();
        D3DSURFACE_DESC desc{};
        check(surface->GetDesc(&desc));
        if (desc.Width != 128 || desc.Format != format)
          throw std::runtime_error("CPU retained cube surface invalid");
        D3DLOCKED_RECT lock{};
        check(surface->LockRect(&lock, nullptr, D3DLOCK_READONLY));
        check(surface->UnlockRect());
        surface.reset();
      }
  for (unsigned repeat = 0; repeat < 64; ++repeat) {
    auto buffer = adopt(new VertexBuffer(512u << 10, D3DUSAGE_DYNAMIC, 0,
                                         D3DFMT_VERTEXDATA, D3DPOOL_DEFAULT));
    auto& storage=*buffer->storage;
    Bytes initial(storage.size,0xa5),partial(96),append(24,0x49);
    std::fill_n(partial.begin(),24,0x37);
    if (!storage.upload(0,initial.data(),storage.size,true) ||
        !storage.upload(24,partial.data(),96,true) ||
        !storage.upload(120,append.data(),24,false))
      throw std::runtime_error("CPU particle upload failed");
    for (size_t i = 0; i < buffer->storage->data->bytes.size(); ++i) {
      const uint8_t expected = i >= 24 && i < 48 ? 0x37 :
                               i >= 120 && i < 144 ? 0x49 : 0;
      if (buffer->storage->data->bytes[i] != expected)
        throw std::runtime_error("NOOVERWRITE lost a live particle slot");
    }
    if (storage.upload(storage.size-4,append.data(),8,false))
      throw std::runtime_error("CPU buffer accepted an out-of-bounds update");
  }
  std::printf("[Metal check] CPU resources: %u cube face/mip uploads, "
              "surface/container lifetimes and 64 particle DISCARD cycles passed\n",
              levelsChecked);
  return 0;
}
int fo2CheckMetalAdapter() {
  using Field=fo2render::StateField;
  using namespace fo2metal;
  auto adapter = adopt(new Adapter());
  D3DPRESENT_PARAMETERS p{};
  p.BackBufferWidth = p.BackBufferHeight = 16;
  p.BackBufferFormat = D3DFMT_A8R8G8B8;
  p.Windowed = 1;
  p.EnableAutoDepthStencil = 1;
  p.AutoDepthStencilFormat = D3DFMT_D24S8;
  DeviceHandle *raw = nullptr;
  auto check = [](HRESULT hr) {
    if (FAILED(hr))
      throw std::runtime_error("D3D9 Metal adapter HRESULT " +
                               std::to_string(uint32_t(hr)));
  };
  {
    // Exercise the command boundary before a guest device or renderer exists.
    RenderContext context(nullptr);
    const int32_t ints[]={2,3,5,7};
    const float floats[]={1,2,3,4};
    backendApplyState(&context,{Field::Raster,0,D3DRS_CULLMODE,D3DCULL_CW});
    backendApplyState(&context,{Field::VertexFloat,255,0,1,nullptr,floats});
    backendStateBlock(&context,nullptr,BlockAction::Begin);
    backendApplyState(&context,{Field::PixelInt,15,0,1,nullptr,ints});
    backendApplyState(&context,{Field::VertexBool,15,0,1,nullptr,ints});
    backendApplyState(&context,{Field::Sampler,3,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP});
    uint32_t cull=0;
    BackendBinding binding;
    if (!backendReadState(&context,{Field::Raster,0,D3DRS_CULLMODE},&cull) || cull!=D3DCULL_CW ||
        !backendReadBinding(&context,{Field::Texture,15},binding) || binding.texture ||
        backendReadBinding(&context,{Field::Texture,16},binding) ||
        backendReadState(&context,{Field::VertexFloat,256},&cull) || context.state.vsF.back()!=4 ||
        context.state.psI.back()!=0 || context.recordState.psI.back()!=7 ||
        context.recordState.vsB.back()!=2 || !context.recordMask.pi[15] ||
        !context.recordMask.vb[15] || !context.recordMask.ss[3][D3DSAMP_ADDRESSU] ||
        SUCCEEDED(context.apply({Field::PixelInt,15,0,2,nullptr,ints})))
      throw std::runtime_error("Standalone state updates or recording failed");
    std::puts("[Metal check] State updates and recording passed without a guest device");
  }
  raw=backendWrapDevice(adapter.get(),p,Renderer::open(hostWindow));
  if (!raw) throw std::runtime_error("Metal device setup failed");
  auto device = adopt(static_cast<Device*>(raw));
  auto readState=[&](const StateRead& read,void* out) {
    if (!backendReadState(device.get(),read,out)) throw std::runtime_error("State query failed");
  };
  {
    auto t=std::make_shared<TextureData>(4,4,3,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,
                                        device->renderer,TextureInit::DecodedDXT);
    Bytes pixels(64,43),read(64);
    if (!t->uploadRGBA(0,4,4,pixels.data(),pixels.size()) || !t->raw[0].empty() ||
        !t->readLevel(0,0,read.data(),read.size(),16) || read!=pixels ||
        t->raw[1]!=Bytes(16,0) || t->raw[2]!=Bytes(4,0))
      throw std::runtime_error("Lazy texture readback or untouched mips failed");
    pixels[0]=91;
    if (!t->uploadRGBA(0,4,4,pixels.data(),pixels.size()) || t->raw[0]!=pixels)
      throw std::runtime_error("Materialized texture update failed");
    std::puts("[Metal check] Lazy decoded texture, readback and subsequent update passed");
  }
  if (device->renderer->texturePolicy().astcLdr4x4) {
    auto t=std::make_shared<TextureData>(4,4,3,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,device->renderer,
                                         TextureInit::BlockChain);
    t->guestDXT=std::make_shared<CompressedTexture>(D3DFMT_DXT1,4,4,3,1);
    t->guestDXT->bytes(0,0)[1]=0xf8;
    t->guestDXT->bytes(0,2)[0]=31;
    if (t->uploadBlocks({Bytes(16)}) || t->uploadBlocks({Bytes(16),Bytes(16),Bytes(15)}))
      throw std::runtime_error("Invalid ASTC chain accepted");
    // Opaque green on GPU, deliberately distinct from red and blue DXT mips.
    Bytes green={0xfc,0xfd,0xff,0xff,0xff,0xff,0xff,0xff,0,0,255,255,0,0,255,255};
    if (!t->uploadBlocks({green,green,green}) || !t->raw[0].empty() ||
        device->renderer->read(t->image).at(1)!=255)
      throw std::runtime_error("ASTC sampling failed");
    uint8_t pixel[4]{};
    if (!t->readLevel(0,2,pixel,sizeof pixel,4) || t->image->blocks || pixel[2]!=255 ||
        t->raw[0][0]!=255 || device->renderer->read(t->image).at(0)!=255)
      throw std::runtime_error("ASTC readback failed to restore DXT pixels");
    std::puts("[Metal check] ASTC sampling and original DXT readback passed");
  }
  if (device->renderer->texturePolicy().bc123) {
    auto t=std::make_shared<TextureData>(4,4,3,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,device->renderer,
                                         TextureInit::BlockChain);
    if (!t->raw[0].empty() || !t->image->rgba[0].empty())
      throw std::runtime_error("BC texture allocated unused pixels");
    t->guestDXT=std::make_shared<CompressedTexture>(D3DFMT_DXT1,4,4,3,1);
    t->guestDXT->bytes(0,0)[1]=0xf8;
    t->guestDXT->bytes(0,2)[0]=31;
    if (!t->uploadBlocks() || !t->image->blocks || !t->raw[0].empty())
      throw std::runtime_error("BC storage retained unpacked pixels");
    uint8_t pixel[4]{};
    if (!t->readLevel(0,2,pixel,sizeof pixel,4) || t->image->blocks || pixel[2]!=255 ||
        t->raw[0][0]!=255 || t->raw[0]!=t->image->rgba[0])
      throw std::runtime_error("BC readback failed to restore writable mip storage");
    std::puts("[Metal check] BC storage and CPU readback passed");
  }
  fo2CheckMetalBridgeState(raw);
  {
    auto* native=static_cast<Device*>(raw);
    auto& live=native->state;
    std::weak_ptr<SurfaceStorage> oldColor=live.target,oldDepth=live.depth;
    if (live.target->wrapper || live.depth->wrapper)
      throw std::runtime_error("Default attachments retained guest wrappers");
    auto resized=p;
    resized.BackBufferWidth=24;
    resized.BackBufferHeight=12;
    resized.EnableAutoDepthStencil=0;
    check(device->Reset(&resized));
    if (!oldColor.expired() || !oldDepth.expired() || live.depth || live.depthTarget ||
        live.target!=native->back || live.target->wrapper ||
        live.colorTarget->width!=24 || live.colorTarget->height!=12)
      throw std::runtime_error("Reset retained stale color or depth attachments");
    SurfaceHandle *back=nullptr,*target=nullptr;
    check(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&back));
    check(device->GetRenderTarget(0,&target));
    if (!back || back!=target)
      throw std::runtime_error("Backbuffer and default target identity mismatch");
    back->release();
    target->release();
    check(device->Reset(&p));
    if (!live.depthTarget || !live.depthTarget->stencil || live.depthTarget->width!=16 ||
        live.depthTarget->height!=16 || live.depth->wrapper || live.target->wrapper)
      throw std::runtime_error("Reset did not recreate native depth/stencil");
    std::puts("[Metal check] Native attachment resize, depth disable/restore and backbuffer identity passed");
  }
  {
    auto vb=adopt(new VertexBuffer(128,D3DUSAGE_DYNAMIC,0x112,D3DFMT_VERTEXDATA,D3DPOOL_DEFAULT));
    auto ib=adopt(new IndexBuffer(64,0,0,D3DFMT_INDEX16,D3DPOOL_MANAGED));
    std::weak_ptr<BufferStorage> vertices=vb->storage,indices=ib->storage;
    vb->storage->data->bytes[12]=42;
    ib->storage->data->bytes[0]=7;
    check(device->BeginStateBlock());
    backendApplyState(static_cast<Device*>(raw),{Field::Stream,2,12,24,backendGeometry(vb.get())});
    backendApplyState(static_cast<Device*>(raw),{Field::Indices,0,0,0,backendGeometry(ib.get())});
    BlockHandle* recorded=nullptr;
    check(device->EndStateBlock(&recorded));
    auto block=adopt(recorded);
    vb.reset();
    ib.reset();
    if (vertices.expired() || indices.expired() || vertices.lock()->wrapper || indices.lock()->wrapper)
      throw std::runtime_error("State block lost geometry or retained guest wrappers");
    check(block->Apply());
    block.reset();
    VertexBufferHandle* stream=nullptr;
    IndexBufferHandle* elements=nullptr;
    UINT offset=0,stride=0;
    check(device->GetStreamSource(2,&stream,&offset,&stride));
    check(device->GetIndices(&elements));
    auto streamOwner=adopt(stream);
    auto indexOwner=adopt(elements);
    if (!stream || !elements || offset!=12 || stride!=24 ||
        backendGeometry(stream)!=vertices.lock().get() || backendGeometry(elements)!=indices.lock().get() ||
        backendGeometry(stream)->data->bytes[12]!=42 || backendGeometry(elements)->data->bytes[0]!=7)
      throw std::runtime_error("Restored geometry lost storage or stream layout");
    D3DVERTEXBUFFER_DESC vd{};
    D3DINDEXBUFFER_DESC id{};
    check(stream->GetDesc(&vd));
    check(elements->GetDesc(&id));
    BackendBinding query{};
    if (!backendReadBinding(device.get(),{Field::Stream,2},query) ||
        query.geometry.get()!=backendGeometry(stream) || query.offset!=offset || query.stride!=stride)
      throw std::runtime_error("Restored stream query lost native layout");
    if (!backendReadBinding(device.get(),{Field::Indices},query) || query.offset || query.stride)
      throw std::runtime_error("Index storage query failed");
    auto duplicate=adopt(backendAcquireGeometry(query.geometry));
    query={};
    if (duplicate.get()!=elements || vd.FVF!=0x112 || vd.Size!=128 || vd.Usage!=D3DUSAGE_DYNAMIC ||
        id.Format!=D3DFMT_INDEX16 || id.Size!=64 || id.Pool!=D3DPOOL_MANAGED)
      throw std::runtime_error("Recreated buffer identity or description mismatch");
    duplicate.reset();
    streamOwner.reset();
    indexOwner.reset();
    check(device->apply({Field::Stream,2,0,0,nullptr}));
    check(device->apply({Field::Indices,0,0,0,nullptr}));
    if (!vertices.expired() || !indices.expired())
      throw std::runtime_error("Unbound geometry retained");
    std::puts("[Metal check] State block restored vertex and index storage after wrapper retirement");
  }
  {
    ImageHandle* texture=nullptr;
    check(backendCreateTexture(raw,8,4,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&texture));
    auto owner=adopt(texture);
    auto queued=backendSceneImage(texture,false);
    if (!queued || queued!=backendSceneImage(texture,false) || backendSceneImage(texture,true) ||
        backendSceneImage(nullptr,false) || backendSceneImage(raw,false))
      throw std::runtime_error("Scene texture resolution failed");
    owner.reset();
    if (queued->width!=8 || queued->height!=4 || queued->faces!=1)
      throw std::runtime_error("Scene texture lost after guest release");
  }
  {
    auto& live=static_cast<Device*>(raw)->state;
    // A prepared program needs no wrapper until the guest explicitly queries it.
    const std::vector<uint32_t> vs={0xfffe0101,0x1fffe,0xffff,0xffff},ps={0xffff0101,0xffff};
    std::unique_ptr<MaterialBindings,decltype(&backendDestroyMaterialBindings)> saved(
        backendCreateMaterialBindings(0,vs,ps),backendDestroyMaterialBindings);
    const auto pair=backendMaterialPrograms(saved.get());
    if (!backendVerifyMaterialPrograms(saved.get(),vs,ps) || saved->vertex->wrapper || saved->pixel->wrapper)
      throw std::runtime_error("Prepared program storage or ownership mismatch");
    std::weak_ptr<ShaderStorage> v=saved->vertex,pix=saved->pixel;
    fo2render::MaterialPass pass{};
    if (!pass.append({Field::VertexProgram,0,0,0,pair.vertex}) ||
        !pass.append({Field::PixelProgram,0,0,0,pair.pixel}))
      throw std::runtime_error("Prepared program pair rejected");
    backendMaterialPass(backendCommandContext(raw),{pass.fields.data(),pass.count});
    saved.reset();
    if (v.expired() || pix.expired() || live.vs.get()!=pair.vertex || live.ps.get()!=pair.pixel ||
        live.vs->wrapper || live.ps->wrapper)
      throw std::runtime_error("Program lifetime after material retirement");
    VertexShaderHandle* queried=nullptr;
    check(device->GetVertexShader(&queried));
    auto owner=adopt(queried);
    if (!owner || backendPipelineResource(queried)!=pair.vertex)
      throw std::runtime_error("Queried program changed storage");
    owner.reset();
    saved.reset(backendCreateMaterialBindings(4,{},ps));
    const auto box=backendMaterialPrograms(saved.get());
    if (box.vertex || !backendVerifyMaterialPrograms(saved.get(),{},ps))
      throw std::runtime_error("Pixel-only material has a vertex program");
    backendApplyState(backendCommandContext(raw),{Field::VertexProgram,0,0,0,box.vertex});
    backendApplyState(backendCommandContext(raw),{Field::PixelProgram,0,0,0,box.pixel});
    if (!v.expired() || !pix.expired() || live.vs || live.ps.get()!=box.pixel)
      throw std::runtime_error("Prepared shader replacement retained stale state");
    check(device->apply({Field::PixelProgram,0,0,0,nullptr}));
    std::puts("[Metal check] Prepared program lifetime, lazy query and pixel-only replacement passed");
  }
  {
    auto& live=static_cast<Device*>(raw)->state;
    // A recorded shader can be identified and restored without translating it.
    const DWORD vcode[]={0xfffe0200,0x0000ffff},pcode[]={0xffff0200,0x0000ffff};
    auto vertex=adopt(new VertexShader(vcode,true));
    auto pixel=adopt(new PixelShader(pcode,false));
    const D3DVERTEXELEMENT9 elements[]={
        {0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
        {0,12,D3DDECLTYPE_FLOAT2,0,D3DDECLUSAGE_TEXCOORD,0},D3DDECL_END()};
    auto decl=adopt(new Declaration(elements));
    std::weak_ptr<ShaderStorage> vertexData=vertex->storage,pixelData=pixel->storage;
    std::weak_ptr<DeclarationStorage> layoutData=decl->storage;
    const auto vertexHash=vertex->storage->codeHash,pixelHash=pixel->storage->codeHash;
    const float color[]={1,2,3,4},other[]={5,6,7,8};
    const int integers[]={7,8,9,10};
    const WINBOOL enabled=1;
    check(device->BeginStateBlock());
    backendApplyState(static_cast<Device*>(raw),{Field::Declaration,0,0,0,backendPipelineResource(decl.get())});
    backendApplyState(static_cast<Device*>(raw),{Field::VertexProgram,0,0,0,backendPipelineResource(vertex.get())});
    backendApplyState(static_cast<Device*>(raw),{Field::PixelProgram,0,0,0,backendPipelineResource(pixel.get())});
    backendApplyState(static_cast<Device*>(raw),{Field::PixelFloat,1,0,1,nullptr,color});
    backendApplyState(static_cast<Device*>(raw),{Field::VertexInt,15,0,1,nullptr,integers});
    backendApplyState(static_cast<Device*>(raw),{Field::PixelBool,15,0,1,nullptr,&enabled});
    BlockHandle* recorded=nullptr;
    check(device->EndStateBlock(&recorded));
    auto restore=adopt(recorded);
    if (live.vertexProgram || live.pixelProgram || live.psF[4] || live.vsI[60] || live.psB[15])
      throw std::runtime_error("Shader recording changed live parameters");
    vertex.reset();
    pixel.reset();
    decl.reset();
    if (vertexData.expired() || pixelData.expired() || layoutData.expired() ||
        vertexData.lock()->wrapper || pixelData.lock()->wrapper || layoutData.lock()->wrapper)
      throw std::runtime_error("Shader block retained interfaces or lost storage");
    check(device->apply({Field::VertexFormat,0,0,D3DFVF_XYZ}));
    check(device->apply({Field::PixelFloat,2,0,1,nullptr,other}));
    check(restore->Apply());
    const auto lighting=live.materials().modulation();
    if (live.vertexProgram.hash!=vertexHash || live.pixelProgram.hash!=pixelHash ||
        live.fvf || live.layout.size()!=2 || !live.layout.matches(1,12,Element::Float2,VertexSemantic::TexCoord) ||
        live.vertexProgram.bytes!=sizeof vcode || live.pixelProgram.bytes!=sizeof pcode ||
        lighting.modulation[0]!=1 || lighting.sunlight[0]!=5 ||
        live.psF[4]!=1 || live.psF[8]!=5 || live.vsI[63]!=10 || live.psB[15]!=1)
      throw std::runtime_error("Native shader identity or partial constants lost");
#ifndef FO2_NATIVE_ONLY
    if (!live.vs->variants.empty() || !live.ps->variants.empty())
      throw std::runtime_error("State recording translated a shader");
#endif
    VertexShaderHandle* queried=nullptr;
    check(device->GetVertexShader(&queried));
    auto owner=adopt(queried);
    if (!owner || backendPipelineResource(queried)!=live.vs.get())
      throw std::runtime_error("Shader getter lost storage");
    check(device->apply({Field::VertexProgram,0,0,0,nullptr}));
    check(device->apply({Field::PixelProgram,0,0,0,nullptr}));
    check(device->apply({Field::VertexFormat,0,0,D3DFVF_XYZ}));
    check(restore->Capture());
    check(device->apply({Field::VertexProgram,0,0,0,backendPipelineResource(queried)}));
    owner.reset();
    check(restore->Apply());
    if (live.vertexProgram || live.pixelProgram || live.declaration || live.fvf!=D3DFVF_XYZ ||
        !vertexData.expired() || !pixelData.expired() || !layoutData.expired())
      throw std::runtime_error("Shader unbind left stale program or declaration");
    check(device->Reset(&p));
    std::puts("[Metal check] Shader bindings, partial constants and unbind passed");
  }
  // Recorded setters must leave live state unchanged; Capture and Apply must
  // restore values.
  check(device->apply({Field::Raster,0,D3DRS_CULLMODE,D3DCULL_NONE}));
  check(device->BeginStateBlock());
  check(device->apply({Field::Raster,0,D3DRS_CULLMODE,D3DCULL_CW}));
  DWORD cull = 0;
  readState({Field::Raster,0,D3DRS_CULLMODE},&cull);
  if (cull != D3DCULL_NONE)
    throw std::runtime_error("State recording mutated live state");
  BlockHandle *sb = nullptr;
  check(device->EndStateBlock(&sb));
  auto block = adopt(sb);
  check(block->Apply());
  readState({Field::Raster,0,D3DRS_CULLMODE},&cull);
  if (cull != D3DCULL_CW)
    throw std::runtime_error("State block apply failed");
  check(device->apply({Field::Raster,0,D3DRS_CULLMODE,D3DCULL_NONE}));
  check(block->Capture());
  check(device->apply({Field::Raster,0,D3DRS_CULLMODE,D3DCULL_CW}));
  check(block->Apply());
  readState({Field::Raster,0,D3DRS_CULLMODE},&cull);
  if (cull != D3DCULL_NONE)
    throw std::runtime_error("State block capture failed");
  {
    auto& native=static_cast<Device*>(raw)->state;
    D3DVIEWPORT9 original{},view{1,2,4,3,0.2f,0.8f};
    RECT previousRect{},rect{1,2,5,5};
    readState({Field::Viewport},&original);
    check(device->GetScissorRect(&previousRect));
    check(device->BeginStateBlock());
    backendApplyState(static_cast<Device*>(raw),{Field::Viewport,0,0,0,nullptr,&view});
    backendApplyState(static_cast<Device*>(raw),{Field::Scissor,0,0,0,nullptr,&rect});
    check(device->apply({Field::Raster,0,D3DRS_ALPHATESTENABLE,1}));
    BlockHandle* regionBlock=nullptr;
    check(device->EndStateBlock(&regionBlock));
    auto region=adopt(regionBlock);
    if (native.viewport.width!=original.Width || native.scissor.left!=previousRect.left || native.pipeline.alphaTest())
      throw std::runtime_error("Recording changed live draw region");
    check(region->Apply());
    Draw regionDraw;
    native.bindRaster(regionDraw);
    if (regionDraw.raster.viewport[4]!=view.MinZ || regionDraw.raster.viewport[5]!=view.MaxZ ||
        regionDraw.effects[16]!=1 || regionDraw.effects[17]!=2 || regionDraw.effects[20]!=0.25f ||
        regionDraw.raster.scissor[2]!=4 || regionDraw.raster.scissor[3]!=3 || !native.pipeline.alphaTest())
      throw std::runtime_error("Native draw region or alpha test not restored");
    check(device->apply({Field::Viewport,0,0,0,nullptr,&original}));
    check(device->apply({Field::Scissor,0,0,0,nullptr,&previousRect}));
    check(device->apply({Field::Raster,0,D3DRS_ALPHATESTENABLE,0}));
    auto& live=native.pipeline;
    if (live.raster.cull || live.raster.blendOn || live.srgbMask)
      throw std::runtime_error("Unexpected initial pipeline state");
    check(device->BeginStateBlock());
    backendApplyState(static_cast<Device*>(raw),{Field::Raster,0,D3DRS_ALPHABLENDENABLE,1});
    backendApplyState(static_cast<Device*>(raw),{Field::Sampler,3,D3DSAMP_SRGBTEXTURE,1});
    check(device->apply({Field::Sampler,3,D3DSAMP_MIPFILTER,D3DTEXF_LINEAR}));
    BlockHandle* recorded=nullptr;
    check(device->EndStateBlock(&recorded));
    auto partial=adopt(recorded);
    if (live.raster.blendOn || live.srgbMask || live.samplers[3].mipEnabled)
      throw std::runtime_error("Recording changed native pipeline");
    check(device->apply({Field::Sampler,3,D3DSAMP_ADDRESSW,D3DTADDRESS_CLAMP}));
    check(partial->Apply());
    if (!live.raster.blendOn || live.srgbMask!=8 || !live.samplers[3].mipEnabled ||
        !live.samplers[3].mipLinear || live.samplers[3].address[2]!=D3DTADDRESS_CLAMP)
      throw std::runtime_error("Partial state block overwrote unrelated state");
    check(device->apply({Field::Raster,0,D3DRS_ALPHABLENDENABLE,0}));
    check(device->apply({Field::Sampler,3,D3DSAMP_SRGBTEXTURE,0}));
    check(device->apply({Field::Sampler,3,D3DSAMP_MIPFILTER,D3DTEXF_NONE}));
    check(partial->Capture());
    check(device->apply({Field::Raster,0,D3DRS_ALPHABLENDENABLE,1}));
    check(device->apply({Field::Sampler,3,D3DSAMP_SRGBTEXTURE,1}));
    check(device->apply({Field::Sampler,3,D3DSAMP_ADDRESSW,D3DTADDRESS_WRAP}));
    check(partial->Apply());
    if (live.raster.blendOn || live.srgbMask || live.samplers[3].mipEnabled ||
        live.samplers[3].address[2]!=D3DTADDRESS_WRAP)
      throw std::runtime_error("Native pipeline capture failed");
    if (SUCCEEDED(device->apply({Field::Sampler,16,1,1})) ||
        SUCCEEDED(device->apply({Field::Sampler,0,16,1})) || SUCCEEDED(device->apply({Field::Raster,0,256,1})))
      throw std::runtime_error("Out-of-range state accepted");
    CubeHandle* cube=nullptr;
    check(backendCreateCubeTexture(raw,8,0,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&cube));
    auto resource=adopt(cube);
    if (!backendSceneImage(cube,true) || backendSceneImage(cube,false))
      throw std::runtime_error("Scene cube resolution failed");
    if (resource->GetLevelCount()!=4) throw std::runtime_error("Cube mip count mismatch");
    std::puts("[Metal check] Native pipeline recording, partial restore and cube creation passed");
    auto& bindings=static_cast<Device*>(raw)->state;
    {
      auto* context=backendCommandContext(raw);
      std::unique_ptr<MaterialBindings,decltype(&backendDestroyMaterialBindings)> saved(
          backendCreateMaterialBindings(4,{},{0xffff0101,0xffff}),backendDestroyMaterialBindings);
      check(device->apply({Field::Texture,3,0,0,backendTexture(cube)}));
      backendMaterialBindings(context,saved.get(),false);
      check(device->apply({Field::Texture,3,0,0,nullptr}));
      check(device->apply({Field::Sampler,3,D3DSAMP_SRGBTEXTURE,1}));
      check(device->apply({Field::Sampler,4,D3DSAMP_SRGBTEXTURE,1}));
      backendMaterialBindings(context,saved.get(),true);
      if (!bindings.sampled[3].image || live.srgbMask!=16)
        throw std::runtime_error("Partial material restore changed adjacent sampler");
      check(device->apply({Field::Texture,3,0,0,nullptr}));
      check(device->apply({Field::Sampler,4,D3DSAMP_SRGBTEXTURE,0}));
      backendMaterialBindings(context,saved.get(),false);
      check(device->apply({Field::Texture,3,0,0,backendTexture(cube)}));
      backendMaterialBindings(context,saved.get(),true);
      if (bindings.sampled[3].image || live.srgbMask)
        throw std::runtime_error("Material recapture retained stale texture");
      std::puts("[Metal check] Material texture and sampler restore passed");
    }
    auto first=adopt(new VertexBuffer(64,0,0,D3DFMT_VERTEXDATA,D3DPOOL_MANAGED));
    auto second=adopt(new VertexBuffer(128,0,0,D3DFMT_VERTEXDATA,D3DPOOL_MANAGED));
    auto index=adopt(new IndexBuffer(32,0,0,D3DFMT_INDEX32,D3DPOOL_MANAGED));
    check(device->apply({Field::Stream,1,4,12,backendGeometry(first.get())}));
    check(device->BeginStateBlock());
    check(device->apply({Field::StreamRate,1,0,D3DSTREAMSOURCE_INSTANCEDATA|2}));
    check(device->apply({Field::Indices,0,0,0,backendGeometry(index.get())}));
    backendApplyState(static_cast<Device*>(raw),{Field::Texture,3,0,0,backendTexture(cube)});
    BlockHandle* recordedBindings=nullptr;
    check(device->EndStateBlock(&recordedBindings));
    auto restore=adopt(recordedBindings);
    if (bindings.sampled[3].image || bindings.indexBuffer || bindings.rates[1].step)
      throw std::runtime_error("Recording changed active bindings");
    check(device->apply({Field::Stream,1,8,24,backendGeometry(second.get())}));
    check(restore->Apply());
    Draw snapshot;
    bindings.bindGeometry(snapshot);
    if (snapshot.streams[1]!=second->storage->data || snapshot.offsets[1]!=8 || snapshot.strides[1]!=24 ||
        snapshot.stepRates[1]!=2 || snapshot.perInstanceMask!=2 || snapshot.indexSize!=4 ||
        snapshot.indices!=index->storage->data || !bindings.sampled[3].image || bindings.sampled[3].image->faces!=6)
      throw std::runtime_error("Stream rate restore replaced a buffer or lost a binding");
    check(device->apply({Field::Indices,0,0,0,nullptr}));
    check(device->apply({Field::Stream,1,0,0,nullptr}));
    check(device->apply({Field::StreamRate,1,0,1}));
    check(device->apply({Field::Texture,3,0,0,nullptr}));
    check(restore->Capture());
    check(device->apply({Field::Texture,3,0,0,backendTexture(cube)}));
    check(restore->Apply());
    if (bindings.sampled[3].image || bindings.indexBuffer || bindings.vertices[1].data ||
        snapshot.streams[1]!=second->storage->data || snapshot.indices!=index->storage->data)
      throw std::runtime_error("Unbind invalidated draw or left stale resources");

    auto previous=bindings.target;
    auto previousDepth=bindings.depth;
    D3DVIEWPORT9 viewport{}; readState({Field::Viewport},&viewport);
    ImageHandle* targetTexture=nullptr;
    check(backendCreateTexture(raw,16,8,2,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&targetTexture));
    auto targetOwner=adopt(targetTexture);
    fo2scene::Submission scene;
    scene.images.base=backendSceneImage(targetTexture,false);
    if (!scene.images.base || scene.aliases(bindings.colorTarget))
      throw std::runtime_error("Scene rejected an independent color texture");
    SurfaceHandle* mip=nullptr;
    check(targetOwner->GetSurfaceLevel(1,&mip));
    auto mipOwner=adopt(mip);
    check(device->apply({Field::ColorTarget,0,0,0,backendSurface(mip)}));
    check(device->apply({Field::DepthTarget,0,0,0,nullptr}));
    check(device->apply({Field::Texture,3,0,0,backendTexture(targetTexture)}));
    bindings.bindTargets(snapshot);
    if (!snapshot.color || snapshot.color->baseLevel!=1 || snapshot.depth ||
        bindings.viewport.width!=8 || bindings.viewport.height!=4 ||
        !bindings.sampled[3].aliases(snapshot.color) || !scene.aliases(snapshot.color))
      throw std::runtime_error("Mip target view, viewport or alias mismatch");
    mipOwner.reset();
    targetOwner.reset();
    if (bindings.target->wrapper || bindings.target->data->wrapper)
      throw std::runtime_error("Bound mip retained surface or texture wrapper");
    check(device->apply({Field::Texture,3,0,0,nullptr}));
    check(device->apply({Field::ColorTarget,0,0,0,previous.get()}));
    check(device->apply({Field::DepthTarget,0,0,0,previousDepth.get()}));
    check(device->apply({Field::Viewport,0,0,0,nullptr,&viewport}));
    if (bindings.colorTarget!=previous->view || bindings.depthTarget!=previousDepth->view)
      throw std::runtime_error("Target restore failed");
    std::puts("[Metal check] Native bindings, independent stream rate, target mip and depth restore passed");
  }
#ifndef FO2_NATIVE_ONLY
  ImageHandle *tex = nullptr;
  check(device->CreateTexture(2, 2, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED,
                              &tex, nullptr));
  auto texture = adopt(tex);
  D3DLOCKED_RECT lock{};
  check(tex->LockRect(0, &lock, nullptr, 0));
  uint32_t pixels[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffffff};
  for (unsigned y = 0; y < 2; ++y)
    std::memcpy(static_cast<uint8_t *>(lock.pBits) + y * lock.Pitch,
                pixels + y * 2, 8);
  check(tex->UnlockRect(0));
  check(device->apply({Field::Texture,0,0,0,backendTexture(tex)}));
  check(device->apply({Field::Sampler,0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP}));
  check(device->apply({Field::Sampler,0,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP}));
  struct Vertex {
    float x, y, z, w;
    uint32_t color;
    float u, v;
  };
  Vertex vertices[] = {{-0.5, -0.5, 0.5, 1, 0xffffffff, 0, 0},
                       {31.5, -0.5, 0.5, 1, 0xffffffff, 2, 0},
                       {-0.5, 31.5, 0.5, 1, 0xffffffff, 0, 2}};
  check(device->apply({Field::VertexFormat,0,0,D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1}));
  check(device->Clear(0, nullptr,
                      D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0,
                      1, 0));
  check(
      device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, vertices, sizeof(Vertex)));
  SurfaceHandle *source = nullptr;
  check(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &source));
  auto back = adopt(source);
  SurfaceHandle *dest = nullptr;
  check(device->CreateOffscreenPlainSurface(16, 16, D3DFMT_A8R8G8B8,
                                            D3DPOOL_SYSTEMMEM, &dest, nullptr));
  auto staging = adopt(dest);
  check(device->GetRenderTargetData(source, dest));
  check(dest->LockRect(&lock, nullptr, D3DLOCK_READONLY));
  auto read = [&](unsigned x, unsigned y) {
    uint32_t v;
    std::memcpy(&v, static_cast<uint8_t *>(lock.pBits) + y * lock.Pitch + x * 4,
                4);
    return v;
  };
  if (read(4, 4) != 0xffff0000 || read(12, 4) != 0xff00ff00 ||
      read(4, 12) != 0xff0000ff || read(12, 12) != 0xffffffff)
    throw std::runtime_error(
        "Fixed pipeline texture orientation or BGRA readback failed");
  check(dest->UnlockRect());
  // The queued path and immediate guest calls must agree on index width,
  // fan expansion, channel order and which bindings are consumed.
  {
    auto& live=static_cast<Device*>(raw)->state;
    for (uint32_t width:{2u,4u}) {
      const uint16_t small[]={0,1,2};
      const uint32_t large[]={0,1,2};
      fo2render::DrawRange range;
      if (!fo2guest::drawRange(width==2 ? 4 : 6,0,1,0,true,range) ||
          !fo2guest::inlineGeometry(range,sizeof(Vertex),3,width))
        throw std::runtime_error("Invalid inline triangle");
      backendClear(static_cast<Device*>(raw),{0,D3DCLEAR_TARGET,0,1,0},nullptr);
      backendSubmit(static_cast<Device*>(raw),DrawPacket(range),vertices,width==2 ? static_cast<const void*>(small) : large);
      if (live.vertices[0].data || live.strides[0] || live.indexBuffer || live.indexBytes ||
          live.streams[0] || live.indices)
        throw std::runtime_error("Inline draw left stale bindings");
      check(backendTransfer({SurfaceTransfer::Kind::Readback},backendSurface(source),backendSurface(dest)) ? D3D_OK : D3DERR_INVALIDCALL);
      check(dest->LockRect(&lock,nullptr,D3DLOCK_READONLY));
      if (read(4,4)!=0xffff0000 || read(12,12)!=0xffffffff)
        throw std::runtime_error("Inline indexed draw readback failed");
      check(dest->UnlockRect());
    }
    std::puts("[Metal check] Native clear, inline 16/32-bit draws, fan, unbind and readback passed");
  }
  // Opposite winding must update distinct stencil faces. Verify both modes
  // through color readback, including a mode switch using the cached states.
  {
    BlockHandle *savedRaw = nullptr;
    check(device->CreateStateBlock(D3DSBT_ALL, &savedRaw));
    auto saved = adopt(savedRaw);
    check(device->apply({Field::Texture,0,0,0,nullptr}));
    check(device->apply({Field::Raster,0,D3DRS_ZENABLE,0}));
    check(device->apply({Field::Raster,0,D3DRS_CULLMODE,D3DCULL_NONE}));
    check(device->apply({Field::Raster,0,D3DRS_STENCILENABLE,1}));
    check(device->apply({Field::Raster,0,D3DRS_STENCILMASK,255}));
    check(device->apply({Field::Raster,0,D3DRS_STENCILWRITEMASK,255}));
    check(device->apply({Field::TextureStage,0,D3DTSS_COLOROP,D3DTOP_SELECTARG1}));
    check(device->apply({Field::TextureStage,0,D3DTSS_COLORARG1,D3DTA_TFACTOR}));
    check(device->apply({Field::TextureStage,0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1}));
    check(device->apply({Field::TextureStage,0,D3DTSS_ALPHAARG1,D3DTA_TFACTOR}));
    Vertex faces[] = {
        {-.5f, -.5f, .5f, 1, ~0u, 0, 0},
        {7.5f, -.5f, .5f, 1, ~0u, 0, 0},
        {-.5f, 15.5f, .5f, 1, ~0u, 0, 0},
        {7.5f, -.5f, .5f, 1, ~0u, 0, 0},
        {7.5f, 15.5f, .5f, 1, ~0u, 0, 0},
        {-.5f, 15.5f, .5f, 1, ~0u, 0, 0},
        {7.5f, -.5f, .5f, 1, ~0u, 0, 0},
        {7.5f, 15.5f, .5f, 1, ~0u, 0, 0},
        {15.5f, -.5f, .5f, 1, ~0u, 0, 0},
        {15.5f, -.5f, .5f, 1, ~0u, 0, 0},
        {7.5f, 15.5f, .5f, 1, ~0u, 0, 0},
        {15.5f, 15.5f, .5f, 1, ~0u, 0, 0}};
    for (bool twoSided : {true, false, true}) {
      check(device->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_STENCIL,
                          0xff000000, 1, 0));
      check(device->apply({Field::Raster,0,D3DRS_COLORWRITEENABLE,0}));
      check(device->apply({Field::Raster,0,D3DRS_TWOSIDEDSTENCILMODE,twoSided}));
      check(device->apply({Field::Raster,0,D3DRS_STENCILFUNC,D3DCMP_ALWAYS}));
      check(device->apply({Field::Raster,0,D3DRS_CCW_STENCILFUNC,D3DCMP_ALWAYS}));
      check(device->apply({Field::Raster,0,D3DRS_STENCILPASS,D3DSTENCILOP_REPLACE}));
      check(device->apply({Field::Raster,0,D3DRS_CCW_STENCILPASS,D3DSTENCILOP_INCRSAT}));
      check(device->apply({Field::Raster,0,D3DRS_STENCILREF,3}));
      check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 4, faces, sizeof(Vertex)));
      check(device->apply({Field::Raster,0,D3DRS_TWOSIDEDSTENCILMODE,0}));
      check(device->apply({Field::Raster,0,D3DRS_COLORWRITEENABLE,15}));
      check(device->apply({Field::Raster,0,D3DRS_STENCILWRITEMASK,0}));
      check(device->apply({Field::Raster,0,D3DRS_STENCILPASS,D3DSTENCILOP_KEEP}));
      check(device->apply({Field::Raster,0,D3DRS_STENCILFUNC,D3DCMP_EQUAL}));
      check(device->apply({Field::Raster,0,D3DRS_TEXTUREFACTOR,0xffff0000}));
      check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, vertices, sizeof(Vertex)));
      check(device->apply({Field::Raster,0,D3DRS_STENCILREF,1}));
      check(device->apply({Field::Raster,0,D3DRS_TEXTUREFACTOR,0xff00ff00}));
      check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, vertices, sizeof(Vertex)));
      check(device->GetRenderTargetData(source, dest));
      check(dest->LockRect(&lock, nullptr, D3DLOCK_READONLY));
      bool correct = read(4, 8) == 0xffff0000 &&
                     read(12, 8) == (twoSided ? 0xff00ff00 : 0xffff0000);
      check(dest->UnlockRect());
      if (!correct)
        throw std::runtime_error("Clockwise/CCW stencil or mode transition failed");
      check(device->apply({Field::Raster,0,D3DRS_STENCILWRITEMASK,255}));
    }
    check(saved->Apply());
    std::fprintf(stderr, "[Metal check] adapter: two-sided stencil winding and mode transitions passed\n");
  }
  // Exercise the actual PS 1.1 menu path: mutable t0 plus a dependent read.
  for (unsigned op : {0u, 69u, 70u}) {
    std::vector<DWORD> code = {0xffff0101, 66, 0xb00f0000}; // tex t0
    if (op) code.insert(code.end(), {op, 0xb00f0001, 0xb0e40000}); // dependent read into t1
    code.insert(code.end(), {5, 0x800f0000, 0x90e40000, op ? 0xb0e40001u : 0xb0e40000u, 0xffff}); // mul r0, v0, sampled
    PixelShaderHandle *legacy = nullptr;
    check(device->CreatePixelShader(code.data(), &legacy));
    auto shader = adopt(legacy);
    check(device->apply({Field::PixelProgram,0,0,0,backendPipelineResource(legacy)}));
    check(device->apply({Field::Texture,1,0,0,backendTexture(tex)}));
    check(device->apply({Field::Sampler,1,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP}));
    check(device->apply({Field::Sampler,1,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP}));
    check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, vertices,
                                  sizeof(Vertex)));
    check(device->GetRenderTargetData(source, dest));
    check(dest->LockRect(&lock, nullptr, D3DLOCK_READONLY));
    bool match =
        op == 69 ? (read(4, 4) == 0xffffffff && read(12, 4) == 0xff00ff00 &&
                    read(4, 12) == 0xff00ff00 && read(12, 12) == 0xffffffff)
                 : (read(4, 4) == 0xffff0000 && read(12, 4) == 0xff00ff00 &&
                    read(4, 12) == 0xff0000ff && read(12, 12) == 0xffffffff);
    check(dest->UnlockRect());
    if (!match)
      throw std::runtime_error(
          "Legacy PS 1.1 texture/dependent readback failed");
    check(device->apply({Field::PixelProgram,0,0,0,nullptr}));
  }
  // Reset may unbind a texture while a programmable shader still uses s0.
  // Keep the same render pass across the bound and null draws.
  {
    DWORD code[] = {0xffff0101, 66, 0xb00f0000, 1, 0x800f0001, 0xb0e40000,
                    1, 0x800f0000, 0x80e40001, 0xffff};
    PixelShaderHandle *rawPS = nullptr;
    check(device->CreatePixelShader(code, &rawPS));
    auto ps = adopt(rawPS);
    check(device->apply({Field::PixelProgram,0,0,0,backendPipelineResource(rawPS)}));
    check(device->apply({Field::Raster,0,D3DRS_SCISSORTESTENABLE,1}));
    RECT left = {0, 0, 8, 16}, right = {8, 0, 16, 16};
    check(device->apply({Field::Scissor,0,0,0,nullptr,&left}));
    check(device->apply({Field::Texture,0,0,0,backendTexture(tex)}));
    check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, vertices,
                                  sizeof(Vertex)));
    check(device->apply({Field::Scissor,0,0,0,nullptr,&right}));
    check(device->apply({Field::Texture,0,0,0,nullptr}));
    check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, vertices,
                                  sizeof(Vertex)));
    check(device->GetRenderTargetData(source, dest));
    check(dest->LockRect(&lock, nullptr, D3DLOCK_READONLY));
    bool ok = read(4, 4) == 0xffff0000 && read(4, 12) == 0xff0000ff &&
              read(12, 4) == 0xff000000 && read(12, 12) == 0xff000000;
    check(dest->UnlockRect());
    if (!ok)
      throw std::runtime_error("Bound-to-null sampler transition failed");
    check(device->apply({Field::Texture,0,0,0,backendTexture(tex)}));
    check(device->apply({Field::PixelProgram,0,0,0,nullptr}));
    check(device->apply({Field::Raster,0,D3DRS_SCISSORTESTENABLE,0}));
  }
  // HUD fade: real D3DCOLOR vertices, an orthographic VS and textured PS 1.1.
  const auto hudVS = loadShaderFixture(0xe539ac0c9672e9baull,84);
  const auto hudPS = loadShaderFixture(0x12ac2783e5b09938ull,32);
  if (!hudVS.empty() && !hudPS.empty()) {
    DWORD vsCode[21], psCode[8];
    std::memcpy(vsCode, hudVS.data(), sizeof vsCode);
    std::memcpy(psCode, hudPS.data(), sizeof psCode);
    VertexShaderHandle *rawVS = nullptr;
    PixelShaderHandle *rawPS = nullptr;
    check(device->CreateVertexShader(vsCode, &rawVS));
    check(device->CreatePixelShader(psCode, &rawPS));
    auto vs = adopt(rawVS);
    auto ps = adopt(rawPS);
    D3DVERTEXELEMENT9 elements[] = {
        {0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0},
        {0, 12, D3DDECLTYPE_D3DCOLOR, 0, D3DDECLUSAGE_COLOR, 0},
        {0, 16, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0},
        D3DDECL_END()};
    DeclarationHandle *rawDecl = nullptr;
    check(device->CreateVertexDeclaration(elements, &rawDecl));
    auto decl = adopt(rawDecl);
    check(device->apply({Field::VertexProgram,0,0,0,backendPipelineResource(rawVS)}));
    check(device->apply({Field::PixelProgram,0,0,0,backendPipelineResource(rawPS)}));
    check(device->apply({Field::Declaration,0,0,0,backendPipelineResource(rawDecl)}));
    const auto& layout=static_cast<Device*>(raw)->state.layout;
    auto spriteLayout=[&] {
      return layout.size()==3 && layout.matches(0,0,Element::Float3,VertexSemantic::Position) &&
          layout.matches(1,12,Element::Color,VertexSemantic::Color) &&
          layout.matches(2,16,Element::Float2,VertexSemantic::TexCoord);
    };
    check(device->BeginStateBlock());
    check(device->apply({Field::VertexFormat,0,0,D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1}));
    BlockHandle* recordedLayout=nullptr;
    check(device->EndStateBlock(&recordedLayout));
    auto layoutBlock=adopt(recordedLayout);
    if (!spriteLayout()) throw std::runtime_error("Recording changed native vertex layout");
    check(layoutBlock->Apply());
    if (!layout.matches(0,0,Element::Float4,VertexSemantic::ScreenPosition) ||
        !layout.matches(2,20,Element::Float2,VertexSemantic::TexCoord))
      throw std::runtime_error("FVF layout not restored");
    check(device->apply({Field::Declaration,0,0,0,backendPipelineResource(rawDecl)}));
    check(layoutBlock->Capture());
    check(device->apply({Field::Declaration,0,0,0,nullptr}));
    if (layout.size()) throw std::runtime_error("Stale vertex layout after unbind");
    check(layoutBlock->Apply());
    if (!spriteLayout()) throw std::runtime_error("Declaration layout not restored");
    float transform[] = {0.125f, 0, 0, -1, 0, -0.125f, 0, 1,
                         0,      0, 1, 0,  0, 0,       0, 1};
    check(device->apply({Field::VertexFloat,0,0,4,nullptr,transform}));
    check(device->apply({Field::Raster,0,D3DRS_ZENABLE,0}));
    check(device->apply({Field::Raster,0,D3DRS_ALPHABLENDENABLE,1}));
    check(device->apply({Field::Raster,0,D3DRS_SRCBLEND,D3DBLEND_SRCALPHA}));
    check(device->apply({Field::Raster,0,D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA}));
    auto nativeDevice=dynamic_cast<Device*>(device.get());
    if(!nativeDevice||!nativeDevice->prepare().hudBoundary)throw std::runtime_error("Actual game HUD shader boundary not recognized");
    check(device->apply({Field::Raster,0,D3DRS_ZENABLE,1}));
    if(!nativeDevice->prepare().hudBoundary)throw std::runtime_error("Depth-enabled native HUD boundary rejected");
    check(device->apply({Field::Raster,0,D3DRS_ZENABLE,0}));
    struct HUDVertex {
      float x, y, z;
      uint32_t color;
      float u, v;
    };
    HUDVertex hud[] = {{-0.5f, -0.5f, 0.5f, 0xffffffff, 0, 0},
                       {31.5f, -0.5f, 0.5f, 0xffffffff, 2, 0},
                       {-0.5f, 31.5f, 0.5f, 0xffffffff, 0, 2}};
    for (unsigned alpha : {255u, 128u, 0u}) {
      for (auto &vertex : hud)
        vertex.color = (alpha << 24) | 0xffffff;
      check(device->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff0000ff, 1, 0));
      check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, hud,
                                    sizeof(HUDVertex)));
      check(device->GetRenderTargetData(source, dest));
      check(dest->LockRect(&lock, nullptr, D3DLOCK_READONLY));
      uint32_t pixel = read(4, 4);
      check(dest->UnlockRect());
      if (std::abs(int((pixel >> 16) & 255) - int(alpha)) > 2 ||
          std::abs(int(pixel & 255) - int(255 - alpha)) > 2)
        throw std::runtime_error("HUD vertex alpha fade failed");
    }
    check(device->apply({Field::VertexProgram,0,0,0,nullptr}));
    check(device->apply({Field::PixelProgram,0,0,0,nullptr}));
    check(device->apply({Field::VertexFormat,0,0,D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1}));
    check(device->apply({Field::Raster,0,D3DRS_ALPHABLENDENABLE,0}));
  }
  // sRGB sampling decodes to linear; sRGB render-target writes encode back.
  check(tex->LockRect(0, &lock, nullptr, 0));
  for (unsigned y = 0; y < 2; ++y)
    for (unsigned x = 0; x < 2; ++x) {
      uint32_t gray = 0xff808080;
      std::memcpy(static_cast<uint8_t *>(lock.pBits) + y * lock.Pitch + x * 4,
                  &gray, 4);
    }
  check(tex->UnlockRect(0));
  check(device->apply({Field::Sampler,0,D3DSAMP_SRGBTEXTURE,1}));
  check(device->apply({Field::Raster,0,D3DRS_ZENABLE,0}));
  auto verifyGray = [&](unsigned expected) {
    check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, vertices,
                                  sizeof(Vertex)));
    check(device->GetRenderTargetData(source, dest));
    check(dest->LockRect(&lock, nullptr, D3DLOCK_READONLY));
    uint32_t gray = read(8, 8);
    check(dest->UnlockRect());
    for (unsigned shift : {0u, 8u, 16u})
      if (std::abs(int((gray >> shift) & 255) - int(expected)) > 2)
        throw std::runtime_error("sRGB sample/target conversion failed");
  };
  verifyGray(55);
  check(device->apply({Field::Raster,0,D3DRS_SRGBWRITEENABLE,1}));
  verifyGray(128);
  // Release external default-pool surfaces before Reset. Managed textures
  // survive, while bindings, viewport and sRGB state return to defaults.
  back.reset();staging.reset();source=nullptr;dest=nullptr;
  for (auto size : {std::array<UINT,2>{24,20}, {16,16}, {32,24}, {16,16}}) {
    p.BackBufferWidth=size[0];p.BackBufferHeight=size[1];
    check(device->Reset(&p));
    D3DVIEWPORT9 viewport{};readState({Field::Viewport},&viewport);
    DWORD srgb=1,sampleSrgb=1,fvf=1;
    readState({Field::Raster,0,D3DRS_SRGBWRITEENABLE},&srgb);
    check(device->GetSamplerState(0,D3DSAMP_SRGBTEXTURE,&sampleSrgb));
    check(device->GetFVF(&fvf));
    if(viewport.X||viewport.Y||viewport.Width!=size[0]||viewport.Height!=size[1]||
       viewport.MinZ!=0||viewport.MaxZ!=1||srgb||sampleSrgb||fvf)
      throw std::runtime_error("Reset did not restore viewport/render defaults");
    SurfaceHandle *rawBack=nullptr,*rawDepth=nullptr,*rawStage=nullptr;
    check(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&rawBack));
    check(device->GetDepthStencilSurface(&rawDepth));
    auto target=adopt(rawBack),depth=adopt(rawDepth);
    D3DSURFACE_DESC colorDesc{},depthDesc{};
    check(target->GetDesc(&colorDesc));check(depth->GetDesc(&depthDesc));
    if(colorDesc.Width!=size[0]||colorDesc.Height!=size[1]||
       depthDesc.Width!=size[0]||depthDesc.Height!=size[1])
      throw std::runtime_error("Reset retained old-sized default surfaces");
    check(device->CreateOffscreenPlainSurface(size[0],size[1],D3DFMT_A8R8G8B8,
                                              D3DPOOL_SYSTEMMEM,&rawStage,nullptr));
    auto readback=adopt(rawStage);
    check(device->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL,
                        0xff0000ff,1,0));
    check(device->apply({Field::VertexFormat,0,0,D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1}));
    check(device->apply({Field::Raster,0,D3DRS_CULLMODE,D3DCULL_NONE}));
    check(device->apply({Field::Texture,0,0,0,backendTexture(tex)}));
    Vertex triangle[]={{-.5f,-.5f,.5f,1,0xffffffff,0,0},
        {float(size[0]*2)-.5f,-.5f,.5f,1,0xffffffff,2,0},
        {-.5f,float(size[1]*2)-.5f,.5f,1,0xffffffff,0,2}};
    check(device->DrawPrimitiveUP(D3DPT_TRIANGLELIST,1,triangle,sizeof(Vertex)));
    check(device->GetRenderTargetData(rawBack,rawStage));
    check(readback->LockRect(&lock,nullptr,D3DLOCK_READONLY));
    const uint32_t pixel=read(size[0]/2,size[1]/2);
    check(readback->UnlockRect());
    for(unsigned shift:{0u,8u,16u})
      if(std::abs(int((pixel>>shift)&255)-128)>2)
        throw std::runtime_error("Managed texture/drawing failed after Reset");
  }
  std::puts("[Metal check] adapter: four resizes/resets, default surfaces/state and managed-texture pixels passed");
  std::puts("[Metal check] adapter: texture lock/upload, FVF, RHW, sampling "
            "orientation, state blocks, BGRA readback and sRGB passed");
#endif
  return 0;
}
void fo2BindLitFixture(fo2render::Draw& draw,fo2scene::LitMaterial kind,const float* vs,const float* ps) {
  fo2metal::bindLighting(draw,kind,fo2guest::MaterialReader{vs,ps});
}
void fo2BindSpriteFixture(fo2render::Draw& draw,fo2scene::Sprite kind) {
  float constants[33*4]{};
  std::copy_n(fo2scene::identity.data(),16,constants);
  std::fill_n(constants+32*4,4,.5f);
  fo2metal::bindSprite(draw,kind,fo2guest::MaterialReader{constants,nullptr}.sprite(kind));
}

#ifndef FO2_NATIVE_ONLY
int fo2CheckMetalFixedShaders(fo2render::Renderer *renderer) {
  using namespace fo2metal;
  State state;
  state.fvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;
  for (unsigned i = 0; i < 8; ++i) {
    auto &s = state.tss[i];
    s[D3DTSS_COLOROP] = D3DTOP_DISABLE;
    s[D3DTSS_TEXCOORDINDEX] = i;
    s[D3DTSS_COLORARG0] = s[D3DTSS_ALPHAARG0] = D3DTA_TFACTOR;
    s[D3DTSS_COLORARG1] = s[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
    s[D3DTSS_COLORARG2] = s[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
    s[D3DTSS_ALPHAOP] = D3DTOP_SELECTARG1;
    s[D3DTSS_RESULTARG] = D3DTA_CURRENT;
  }
  state.tss[0][D3DTSS_COLOROP] = D3DTOP_MODULATE;
  state.textureSlot(0,std::make_shared<TextureData>(
      2, 2, 1, 1, D3DFMT_A8R8G8B8, 0, D3DPOOL_MANAGED, nullptr));
  std::filesystem::create_directories("work/metal/msl");
  unsigned count = 0;
  auto verify = [&](const std::shared_ptr<Shader> &shader) {
    std::string stack;
    for (char c : shader->source) {
      if (c == '(' || c == '[' || c == '{')
        stack += c;
      else if (c == ')' || c == ']' || c == '}') {
        char expected = c == ')' ? '(' : c == ']' ? '[' : '{';
        if (stack.empty() || stack.back() != expected)
          throw std::runtime_error(
              "Generated fixed MSL has unbalanced delimiters");
        stack.pop_back();
      }
    }
    if (!stack.empty())
      throw std::runtime_error("Incomplete generated MSL");
    std::ofstream("work/metal/msl/fixed-" + std::to_string(count++) + ".metal")
        << shader->source;
    if (renderer)
      renderer->validateShader(shader);
    if(!shader->vertex){
      auto variant=std::make_shared<Shader>(*shader);variant->gpu.reset();variant->source=materialOutputSource(shader->source,shader->terrainSpecularMask);
      variant->hash=shaderHash(variant->source.data(),variant->source.size());
      if(renderer)renderer->validateShader(variant);
    }
  };
  for (bool transformed : {false, true}) {
    auto elements = fvfElements(state.fvf);
    auto vs = fixedVertex(state, elements, transformed);
    verify(vs);
    for (auto op : {D3DTOP_MODULATE, D3DTOP_ADD, D3DTOP_LERP}) {
      state.tss[0][D3DTSS_COLOROP] = op;
      verify(fixedPixel(state, *vs));
    }
  }
  std::printf("[Metal check] %u generated fixed-function shaders passed%s\n",
              count, renderer ? " (GPU compilation)" : " (CPU structure)");
  return 0;
}

#endif
std::shared_ptr<fo2render::Image> backendSceneImage(GraphicsObject* object,bool cube) {
    // The wrapper's image identity, dimensions and usage are immutable.
    // Test objects and unsupported resource types have no scene image.
    auto* texture=dynamic_cast<TextureHandle*>(object);
    auto data=fo2metal::textureData(texture);
    if (!data || !data->image || data->image->faces!=(cube ? 6u : 1u)) return {};
    if (data->image->depth || (data->usage&D3DUSAGE_DEPTHSTENCIL)) return {};
    return data->image;
}

bool fo2DrawScene(fo2render::CommandContext* raw,const fo2scene::Submission& packet) {
    auto device=static_cast<fo2metal::RenderContext*>(raw);
    if (!device) return false;
    auto& state=device->state;
    // A rejected packet normally disables native submission for future
    // groups. Strict mode drops just this packet and keeps testing the rest.
    auto reject=[&](const char* reason) {
        if (!fo2metal::strictRace()) {
            std::fprintf(stderr,"[FO2 SCENE REJECT] reason=%s items=%zu\n",reason,packet.items.size());
            return false;
        }
        fo2metal::logRejectedDraw(state,reason,0,false);
        return true;
    };
    if (device->recording) return reject("scene-recording");
    auto color=state.colorTarget;
    auto depth=state.depthTarget;
    const auto& vp=state.viewport;
    if (!color || !depth || vp.x || vp.y || vp.width!=color->width || vp.height!=color->height ||
        depth->width!=color->width || depth->height!=color->height) return reject("scene-target");
    // A previous color pass may be sampled once a different target is bound.
    if (packet.aliases(color)) return reject("scene-feedback");
    return device->renderer->drawScene(packet,color,depth)
        || reject("scene-packet");
}
