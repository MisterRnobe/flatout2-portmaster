#include "texture_input.h"
#include "device_profile.h"
#include "../guest/program_input.h"
#include "../compat/group_packet.h"
#include "../guest/display_queries.h"
#include "../render/host_window.h"
#include "../render/scene_consumer.h"
#include "../d3d9_metal/material_draw.h"
#include "../render/material_selector.h"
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
#include "../guest/material_parameters.h"
#include "../render/presentation.h"
#include "../guest/group_execution.h"
#include <functional>
#include <tuple>
#include "../render/material_geometry.h"
#include "../render/reflection_mode.h"
#include "../render/commands.h"
#include "../render/diagnostic_ppm.h"
#include "../render/diagnostic_mark.h"
#include "../render/car_probe.h"
#include "material_shader.h"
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
#include "../d3d9_metal/effects.h"
#include "../d3d9_metal/vehicle_pass.h"
#include "../d3d9_metal/overlay.h"
#ifndef FO2_NATIVE_ONLY
#include "../d3d9_metal/shader_translation.h"
#include "../d3d9_metal/shader_fixture.h"
#include "../compat/fixed_functions.h"
#endif
#include "texture_interfaces.h"
#include "../d3d9_metal/metal_context.h"
#include <SDL2/SDL.h>
#include "../host/frame_stats.h"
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
extern void fo2CheckHostSession();
extern void fo2CheckPixelOrderingCPU(fo2render::PixelTarget);
extern void fo2CheckMetalDXTUploadCPU(fo2render::PixelTarget);
extern bool fo2MetalRaceActive();
extern bool fo2MetalSSREnabled();
extern "C" uint32_t fo2WaterPhysicalAsset();
extern "C" int fo2OffcameraRayOnlyDraw();
extern const char* fo2MetalWaterTraceLabel();
extern void fo2MetalSetDebugReady(bool);
namespace fo2metal {
using namespace fo2render;
// Wrapper identity and legacy descriptors are needed only by the fixtures.
// Acquisition and final release share a lock so a getter cannot revive a dead wrapper.
static std::recursive_mutex wrapperMutex;
static std::map<const void*,GraphicsObject*> wrappers;
static GraphicsObject* fixtureWrapper(const void* storage) {
  std::lock_guard<std::recursive_mutex> guard(wrapperMutex);
  auto it=wrappers.find(storage);
  return it==wrappers.end() ? nullptr : it->second;
}

struct FixtureBuffer final : BufferStorage {
  const DWORD usage, fvf;
  const D3DFORMAT format;
  const D3DPOOL pool;
  FixtureBuffer(UINT bytes,DWORD u,DWORD f,D3DFORMAT fmt,D3DPOOL p)
      : BufferStorage(bytes,fmt==D3DFMT_VERTEXDATA ? 0 : fmt==D3DFMT_INDEX32 ? 4 : 2,
                      bool(u&D3DUSAGE_DYNAMIC)),usage(u),fvf(f),format(fmt),pool(p) {}
};

template<class Interface,class Storage> class PipelineObject : public Ref<Interface> {
  ULONG releaseOwner() override {
    auto owner=storage;
    std::lock_guard<std::recursive_mutex> guard(wrapperMutex);
    auto remaining=BindingOwner::releaseOwner();
    if (!remaining) wrappers.erase(owner.get());
    return remaining;
  }
public:
  const std::shared_ptr<Storage> storage;
  explicit PipelineObject(std::shared_ptr<Storage> value) : storage(std::move(value)) {
    std::lock_guard<std::recursive_mutex> guard(wrapperMutex);
    if (!wrappers.emplace(storage.get(),this).second)
      throw std::logic_error("Duplicate fixture wrapper");
  }
};
template<class Wrapper,class Storage>
static GraphicsObject* acquirePipeline(const std::shared_ptr<Storage>& value) {
  if (!value) return nullptr;
  std::lock_guard<std::recursive_mutex> guard(wrapperMutex);
  auto* live=fixtureWrapper(value.get());
  if (!live) return new Wrapper(value);
  live->retain();
  return live;
}
template<class Wrapper,class Storage,class Interface>
static HRESULT outputPipeline(const std::shared_ptr<Storage>& value,Interface** out) {
  if (!out) return E_POINTER;
  *out=static_cast<Interface*>(acquirePipeline<Wrapper>(value));
  return D3D_OK;
}

template<class Interface> class BufferObject final : public PipelineObject<Interface,BufferStorage> {
  using Base=PipelineObject<Interface,BufferStorage>;
public:
  using Base::Base;
  BufferObject(UINT bytes,DWORD u,DWORD f,D3DFORMAT fmt,D3DPOOL p)
      : Base(std::make_shared<FixtureBuffer>(bytes,u,f,fmt,p)) {}
  HRESULT GetDesc(typename Interface::Desc* out) override {
    if (!out) return E_POINTER;
    constexpr bool vertex=std::is_same_v<Interface,VertexBufferHandle>;
    const auto& buffer=*this->storage;
    const auto* fixture=dynamic_cast<const FixtureBuffer*>(&buffer);
    *out = {};
    out->Format = fixture ? fixture->format :
        vertex ? D3DFMT_VERTEXDATA : buffer.indexBytes==4 ? D3DFMT_INDEX32 : D3DFMT_INDEX16;
    out->Type = vertex ? D3DRTYPE_VERTEXBUFFER : D3DRTYPE_INDEXBUFFER;
    out->Usage = fixture ? fixture->usage : buffer.dynamic ? D3DUSAGE_DYNAMIC : 0;
    out->Pool = fixture ? fixture->pool : D3DPOOL_DEFAULT;
    out->Size = buffer.size;
    if constexpr (vertex) out->FVF = fixture ? fixture->fvf : 0;
    return D3D_OK;
  }
};
using VertexBuffer = BufferObject<VertexBufferHandle>;
using IndexBuffer = BufferObject<IndexBufferHandle>;
static GraphicsObject* acquireBuffer(const std::shared_ptr<BufferStorage>& buffer) {
  return buffer && buffer->indexBytes ? acquirePipeline<IndexBuffer>(buffer) : acquirePipeline<VertexBuffer>(buffer);
}

template <class Interface> class ShaderObject final : public PipelineObject<Interface,ShaderStorage> {
  using Base=PipelineObject<Interface,ShaderStorage>;
public:
  using Base::Base;
  ShaderObject(const DWORD* tokens,bool vertex) : Base(std::make_shared<ShaderStorage>(fo2guest::program::shaderBytes(tokens),vertex)) {}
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
class Declaration final : public PipelineObject<DeclarationHandle,DeclarationStorage> {
public:
  using PipelineObject::PipelineObject;
  explicit Declaration(const D3DVERTEXELEMENT9* p) : PipelineObject(std::static_pointer_cast<DeclarationStorage>(fo2guest::program::readDeclaration(p))) {}
  HRESULT GetDeclaration(D3DVERTEXELEMENT9 *out,
                                           UINT *count) override {
    return fo2guest::program::queryProgram(storage.get(),out,count);
  }
};
static std::shared_ptr<Image> surfaceImage(SurfaceHandle *);
class Device;
class StateBlock : public Ref<BlockHandle> {
public:
  RecordedState snapshot;
  explicit StateBlock(DeviceHandle* d) : snapshot(dynamic_cast<RenderContext*>(d)) {}
  HRESULT Capture() override { snapshot.capture(); return D3D_OK; }
  HRESULT Apply() override { snapshot.apply(); return D3D_OK; }
};
class Adapter;
class Device : public Ref<DeviceHandle>, public RenderContext {
public:
  std::shared_ptr<RenderContext> retainForSnapshot() override {
    retain();
    return adopt(this);
  }
  HRESULT apply(const StateUpdate& u) {
    return RenderContext::apply(u) ? D3D_OK : D3DERR_INVALIDCALL;
  }
  Adapter *adapter=nullptr;
  static constexpr uint32_t textureBudgetBytes=fo2metal::limits.textureBudgetBytes;
  Device(Adapter *, D3DPRESENT_PARAMETERS, std::shared_ptr<Renderer>);
  ~Device();
  HRESULT reset(D3DPRESENT_PARAMETERS *p);



  UINT GetAvailableTextureMem() override {
    return textureBudgetBytes;
  }
  HRESULT GetDirect3D(AdapterHandle **) override;
  HRESULT GetDeviceCaps(D3DCAPS9 *) override;
  HRESULT GetCreationParameters(D3DDEVICE_CREATION_PARAMETERS *p) override {
    if (!p)
      return E_POINTER;
    *p = {};
    p->DeviceType = D3DDEVTYPE_HAL;
    p->hFocusWindow = reinterpret_cast<HWND>(fo2render::hostWindow());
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
  HRESULT BeginStateBlock() { return begin() ? D3D_OK : D3DERR_INVALIDCALL; }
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
  UINT GetAdapterCount() override { return fo2render::displayProfile().displayCount(); }
  HRESULT GetAdapterIdentifier(UINT,DWORD,D3DADAPTER_IDENTIFIER9* p) override {
    return fo2guest::display::identity(fo2render::displayProfile(),p);
  }
  UINT GetAdapterModeCount(UINT,D3DFORMAT) override { return fo2render::displayProfile().modeCount(); }
  HRESULT EnumAdapterModes(UINT,D3DFORMAT f,UINT n,D3DDISPLAYMODE* p) override {
    return fo2guest::display::mode(fo2render::displayProfile(),n,f,p);
  }
  HRESULT GetAdapterDisplayMode(UINT,D3DDISPLAYMODE* p) override {
    return EnumAdapterModes(0,D3DFMT_X8R8G8B8,0,p);
  }
  HRESULT CheckDeviceType(UINT,D3DDEVTYPE,D3DFORMAT,D3DFORMAT,WINBOOL) override {
    return fo2render::displayProfile().supportsPresentation() ? D3D_OK : D3DERR_NOTAVAILABLE;
  }
  HRESULT CheckDeviceFormat(UINT,D3DDEVTYPE,D3DFORMAT,DWORD usage,D3DRESOURCETYPE type,D3DFORMAT f) override {
    return fo2guest::display::format(fo2render::displayProfile(),f,type,usage);
  }
  HRESULT CheckDeviceMultiSampleType(UINT,D3DDEVTYPE,D3DFORMAT,WINBOOL,D3DMULTISAMPLE_TYPE t,DWORD* quality) override {
    return fo2guest::display::samples(fo2render::displayProfile(),t,quality);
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
  HRESULT GetDeviceCaps(UINT adapter,D3DDEVTYPE type,D3DCAPS9* p) override {
    return fo2guest::display::caps(fo2render::displayProfile(),adapter,type,p);
  }
};

Device::Device(Adapter *a, D3DPRESENT_PARAMETERS p, std::shared_ptr<Renderer> owner)
    : RenderContext(std::move(owner)), adapter(a) {
  reset(&p);
  adapter->retain();
  currentDevice = this;
}
Device::~Device() {
  renderer->wait();
  if (currentDevice==this) currentDevice = nullptr;
  if (adapter) adapter->release();
}
HRESULT Device::GetDirect3D(AdapterHandle **out) {
  if (!out)
    return E_POINTER;
  if (!adapter) return D3DERR_INVALIDCALL;
  *out = adapter;
  adapter->retain();
  return D3D_OK;
}
HRESULT Device::GetDeviceCaps(D3DCAPS9 *p) {
  return fo2guest::display::caps(fo2render::displayProfile(),0,D3DDEVTYPE_HAL,p);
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
HRESULT Device::reset(D3DPRESENT_PARAMETERS *p) {
  if (!p)
    return E_POINTER;
  auto result = resetPresentation({p->BackBufferWidth, p->BackBufferHeight, p->BackBufferFormat,
                                   p->EnableAutoDepthStencil != 0, p->AutoDepthStencilFormat});
  return result == ResetResult::Ready ? D3D_OK : D3DERR_DEVICELOST;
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
  *out = new Surface(makeTexture(
      w, h, 1, 1, f, D3DUSAGE_RENDERTARGET, D3DPOOL_DEFAULT, renderer));
  return D3D_OK;
}
HRESULT Device::CreateDepthStencilSurface(UINT w, UINT h, D3DFORMAT f,
                                          D3DMULTISAMPLE_TYPE ms, DWORD,
                                          WINBOOL, SurfaceHandle **out,
                                          HANDLE *) {
  if (!out || ms != D3DMULTISAMPLE_NONE)
    return D3DERR_INVALIDCALL;
  *out = new Surface(makeTexture(
      w, h, 1, 1, f, D3DUSAGE_DEPTHSTENCIL, D3DPOOL_DEFAULT, renderer));
  return D3D_OK;
}
HRESULT Device::CreateOffscreenPlainSurface(UINT w, UINT h, D3DFORMAT f,
                                            D3DPOOL p, SurfaceHandle **out,
                                            HANDLE *) {
  if (!out)
    return E_POINTER;
  *out =
      new Surface(makeTexture(w, h, 1, 1, f, 0, p, renderer));
  return D3D_OK;
}
HRESULT Device::Clear(DWORD count, const D3DRECT *rects, DWORD flags,
                      D3DCOLOR c, float z, DWORD st) {
  if (count && !rects) return D3DERR_INVALIDCALL;
  std::vector<Scissor> regions;
  regions.reserve(count);
  for (DWORD i=0;i<count;++i)
    regions.push_back({rects[i].x1,rects[i].y1,rects[i].x2,rects[i].y2});
  return clearRegion({count,flags,c,z,st},regions.data()) ? D3D_OK : D3DERR_INVALIDCALL;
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
#ifndef FO2_NATIVE_ONLY
HRESULT Device::DrawPrimitiveUP(D3DPRIMITIVETYPE t, UINT n, const void *data,
                                UINT stride) {
  DrawRange range;
  if (!fo2guest::drawRange(t,0,n,0,false,range) ||
      !fo2guest::inlineGeometry(range,stride,range.count,0)) return D3DERR_INVALIDCALL;
  return drawInline(range,data,nullptr);
}
#endif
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
// Reservation touches only the device lifetime. The render thread fills
// the block at the exact position of Finish/Snapshot in the command stream.
BlockHandle* backendReserveBlock(DeviceHandle* device) {
  return new fo2metal::StateBlock(static_cast<fo2metal::Device*>(device));
}
fo2render::StateSnapshot* backendSnapshot(GraphicsObject* raw) {
  auto* block=dynamic_cast<fo2metal::StateBlock*>(raw);
  return block ? &block->snapshot : nullptr;
}
GraphicsObject* backendAcquireGeometry(const std::shared_ptr<BackendGeometry>& storage) {
  return fo2metal::acquireBuffer(std::static_pointer_cast<fo2metal::BufferStorage>(storage));
}

BackendGeometry* backendGeometry(GraphicsObject* object) {
  if (auto* vb=dynamic_cast<fo2metal::VertexBuffer*>(object)) return vb->storage.get();
  if (auto* ib=dynamic_cast<fo2metal::IndexBuffer*>(object)) return ib->storage.get();
  return nullptr;
}
GraphicsObject* backendCreateGeometry(bool index,UINT bytes,DWORD usage,DWORD formatOrFVF,D3DPOOL pool) {
  if (!index) return new fo2metal::VertexBuffer(bytes,usage,formatOrFVF,D3DFMT_VERTEXDATA,pool);
  if (formatOrFVF!=D3DFMT_INDEX16 && formatOrFVF!=D3DFMT_INDEX32) return nullptr;
  return new fo2metal::IndexBuffer(bytes,usage,0,static_cast<D3DFORMAT>(formatOrFVF),pool);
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
    auto data = makeTexture(128, 128, 1, 1,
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
    auto data = makeTexture(16, 16, 1, 1,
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
    if (textureInterfaces.find(data.get()) || data.use_count()!=1)
      throw std::runtime_error("Retired texture wrapper retained by storage");
    auto recreated=adopt(acquireTexture(data));
    if (!recreated || textureData(recreated.get())!=data)
      throw std::runtime_error("Recreated texture lost storage");
    std::puts("[Metal check] CPU texture identity survives child ownership and wrapper recreation");
  }
  {
    auto data=makeTexture(6,4,2,1,D3DFMT_A8,0,D3DPOOL_MANAGED,nullptr);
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
    auto target=makeTexture(6,4,2,1,D3DFMT_A8,0,D3DPOOL_MANAGED,nullptr);
    auto mismatch=adopt(new Texture2D(makeTexture(6,4,1,1,D3DFMT_A8,0,D3DPOOL_MANAGED,nullptr)));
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
    auto levels=makeTexture(32,32,6,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,nullptr);
    auto cube=makeTexture(32,32,1,6,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,nullptr);
    if (backendCanCopyTexture(levels.get(),cube.get()))
      throw std::runtime_error("Texture copy accepted six mips as six faces");
    auto clone=makeTexture(32,32,6,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,nullptr);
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
    auto data=makeTexture(4,4,1,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,nullptr);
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
  fo2CheckPixelOrderingCPU({makeTexture(4,4,1,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,nullptr)});
  unsigned levelsChecked = 0;
  for (unsigned repeat = 0; repeat < 8; ++repeat)
    for (auto format : {D3DFMT_A8R8G8B8, D3DFMT_A8, D3DFMT_R5G6B5,
                        D3DFMT_L8, D3DFMT_DXT1, D3DFMT_DXT5})
      for (unsigned levels : {1u, 0u}) {
        auto data = makeTexture(128, 128, levels, 6, format,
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
        backendReadState(&context,{Field::VertexFloat,256},&cull) || context.state.properties.bones.back()!=4 ||
        context.state.psI.back()!=0 || context.recordState.psI.back()!=7 ||
        context.recordState.vsB.back()!=2 || !context.recordMask.pi[15] ||
        !context.recordMask.vb[15] || !context.recordMask.ss[3][D3DSAMP_ADDRESSU] ||
        context.apply({Field::PixelInt,15,0,2,nullptr,ints}))
      throw std::runtime_error("Standalone state updates or recording failed");
    std::puts("[Metal check] State updates and recording passed without a guest device");
  }
  fo2CheckHostSession();
  if (currentDevice) throw std::runtime_error("Host session left a current device");
  raw=new Device(adapter.get(),p,Renderer::open(fo2render::hostWindow()));
  if (!raw) throw std::runtime_error("Metal device setup failed");
  auto device = adopt(static_cast<Device*>(raw));
  auto readState=[&](const StateRead& read,void* out) {
    if (!backendReadState(device.get(),read,out)) throw std::runtime_error("State query failed");
  };
  {
    auto t=makeTexture(4,4,3,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,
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
    auto t=makeTexture(4,4,3,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,device->renderer,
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
    auto t=makeTexture(4,4,3,1,D3DFMT_A8B8G8R8,0,D3DPOOL_MANAGED,device->renderer,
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
    if (surfaceInterfaces.find(live.target.get()) || surfaceInterfaces.find(live.depth.get()))
      throw std::runtime_error("Default attachments retained guest wrappers");
    if (fo2render::resetPresentation(native,{24,12,p.BackBufferFormat,false,0}) != fo2render::ResetResult::Ready ||
        live.viewport.width!=24 || live.viewport.height!=12 || live.scissor.right!=24 || live.scissor.bottom!=12)
      throw std::runtime_error("Native presentation resize failed");
    if (!oldColor.expired() || !oldDepth.expired() || live.depth || live.depthTarget ||
        live.target!=native->back || surfaceInterfaces.find(live.target.get()) ||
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
        live.depthTarget->height!=16 || surfaceInterfaces.find(live.depth.get()) || surfaceInterfaces.find(live.target.get()))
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
    if (vertices.expired() || indices.expired() || fixtureWrapper(vertices.lock().get()) || fixtureWrapper(indices.lock().get()))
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
    if (!backendVerifyMaterialPrograms(saved.get(),vs,ps) || fixtureWrapper(saved->vertex.get()) || fixtureWrapper(saved->pixel.get()))
      throw std::runtime_error("Prepared program storage or ownership mismatch");
    std::weak_ptr<ShaderStorage> v=saved->vertex,pix=saved->pixel;
    fo2render::MaterialPass pass{};
    if (!pass.append({Field::VertexProgram,0,0,0,pair.vertex}) ||
        !pass.append({Field::PixelProgram,0,0,0,pair.pixel}))
      throw std::runtime_error("Prepared program pair rejected");
    backendMaterialPass(static_cast<Device*>(raw),{pass.fields.data(),pass.count});
    saved.reset();
    if (v.expired() || pix.expired() || live.vs.get()!=pair.vertex || live.ps.get()!=pair.pixel ||
        fixtureWrapper(live.vs.get()) || fixtureWrapper(live.ps.get()))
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
    backendApplyState(static_cast<Device*>(raw),{Field::VertexProgram,0,0,0,box.vertex});
    backendApplyState(static_cast<Device*>(raw),{Field::PixelProgram,0,0,0,box.pixel});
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
    if (live.vertexProgram || live.pixelProgram || live.properties.light.modulation[0] || live.vsI[60] || live.psB[15])
      throw std::runtime_error("Shader recording changed live parameters");
    vertex.reset();
    pixel.reset();
    decl.reset();
    if (vertexData.expired() || pixelData.expired() || layoutData.expired() ||
        fixtureWrapper(vertexData.lock().get()) || fixtureWrapper(pixelData.lock().get()) || fixtureWrapper(layoutData.lock().get()))
      throw std::runtime_error("Shader block retained interfaces or lost storage");
    check(device->apply({Field::VertexFormat,0,0,D3DFVF_XYZ}));
    check(device->apply({Field::PixelFloat,2,0,1,nullptr,other}));
    check(restore->Apply());
    const auto lighting=live.materials().modulation();
    if (live.vertexProgram.hash!=vertexHash || live.pixelProgram.hash!=pixelHash ||
        live.fvf || live.layout.size()!=2 || !live.layout.matches(1,12,Element::Float2,VertexSemantic::TexCoord) ||
        live.vertexProgram.bytes!=sizeof vcode || live.pixelProgram.bytes!=sizeof pcode ||
        lighting.modulation[0]!=1 || lighting.sunlight[0]!=5 ||
        live.vsI[63]!=10 || live.psB[15]!=1)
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
    if (live.raster.cull!=CullMode::None || live.raster.blendOn || live.srgbMask)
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
        !live.samplers[3].mipLinear || live.samplers[3].address[2]!=AddressMode::ClampToEdge)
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
        live.samplers[3].address[2]!=AddressMode::Repeat)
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
      auto* context=static_cast<Device*>(raw);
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
    if (surfaceInterfaces.find(bindings.target.get()) || textureInterfaces.find(bindings.target->data.get()))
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
  {
    // The fourth vertex would read four bytes beyond the owned snapshot.
    uint8_t bytes[sizeof(vertices)+sizeof(Vertex)-4]{};
    std::memcpy(bytes,vertices,sizeof(vertices));
    const uint16_t indices[]={0,1,3,0,1,2};
    fo2render::DrawRange range{};
    range.primitive=fo2render::Primitive::Triangles;
    range.count=3;
    range.indexed=true;
    range.stride=sizeof(Vertex);
    range.vertexBytes=sizeof(bytes);
    range.indexBytes=3*sizeof(uint16_t);
    if (device->drawInline(range,bytes,indices)!=D3DERR_INVALIDCALL)
      throw std::runtime_error("Four-byte indexed vertex overrun was not rejected");
    check(device->drawInline(range,bytes,indices+3));
  }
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

std::shared_ptr<fo2render::Image> backendSceneImage(GraphicsObject* object,bool cube) {
    // The wrapper's image identity, dimensions and usage are immutable.
    // Test objects and unsupported resource types have no scene image.
    auto* texture=dynamic_cast<TextureHandle*>(object);
    auto data=fo2metal::textureData(texture);
    if (!data || !data->image || data->image->faces!=(cube ? 6u : 1u)) return {};
    if (data->image->depth || data->descriptor.depth) return {};
    return data->image;
}

// The caller owns the renderer and reads back the original attachment.
bool fo2CheckMeshPass(fo2render::Renderer& renderer,const fo2scene::Submission& packet,
                      const std::shared_ptr<fo2render::Image>& color,
                      const std::shared_ptr<fo2render::Image>& depth) {
    fo2metal::RenderContext context(std::shared_ptr<fo2render::Renderer>(std::shared_ptr<void>{},&renderer));
    context.state.setRasterPass({color,depth,{0,0,color->width,color->height}});
    fo2render::RasterPassCache cache;
    auto captured=cache.capture(backendRasterPass(&context),0);
    if (!captured) return false;
    context.state.setRasterPass({packet.images.base,nullptr,{1,2,3,4}});
    cache.invalidate();
    const auto changed=backendRasterPass(&context);
    if (!fo2DrawScene(&context,fo2render::MeshPacket{&packet,nullptr,captured->inputs}) ||
        !changed.sameInputs(backendRasterPass(&context))) return false;
    fo2scene::Submission feedback;
    feedback.images.base=color;
    const auto* error=fo2render::meshPassError({&feedback,nullptr,captured->inputs});
    return error && !std::strcmp(error,"scene-feedback");
}

// Legacy texture interfaces are used only by the reference path and checks.
template<class T> static fo2metal::PixelDevice& pixels(T* handle) {
  auto* device=dynamic_cast<fo2metal::PixelDevice*>(handle);
  if (!device) throw std::invalid_argument("Missing pixel device");
  return *device;
}

TextureHandle* backendAcquireTexture(const std::shared_ptr<BackendTexture>& storage) {
  return fo2metal::acquireTexture(std::static_pointer_cast<fo2metal::TextureData>(storage));
}
BackendSurface* backendSurface(GraphicsObject* object) {
  auto* surface=dynamic_cast<fo2metal::Surface*>(object);
  return surface ? surface->storage.get() : nullptr;
}
BackendTexture* backendTexture(GraphicsObject* object) {
  if (auto* t=dynamic_cast<fo2metal::Texture2D*>(object)) return t->data.get();
  if (auto* t=dynamic_cast<fo2metal::TextureCube*>(object)) return t->data.get();
  return nullptr;
}
HRESULT backendCreateTexture(DeviceHandle* device,UINT w,UINT h,UINT l,DWORD u,
                             D3DFORMAT f,D3DPOOL p,ImageHandle** out,TextureInit init) {
  if (!out) return E_POINTER;
  auto renderer=pixels(device).pixelRenderer();
  *out=new fo2metal::Texture2D(fo2metal::makeTexture(w,h,l,1,f,u,p,renderer,init));
  return D3D_OK;
}
HRESULT backendCreateCubeTexture(DeviceHandle* device,UINT w,UINT l,DWORD u,
                                 D3DFORMAT f,D3DPOOL p,CubeHandle** out) {
  if (!out) return E_POINTER;
  auto renderer=pixels(device).pixelRenderer();
  *out=new fo2metal::TextureCube(fo2metal::makeTexture(w,w,l,6,f,u,p,renderer));
  return D3D_OK;
}
