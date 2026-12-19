#include "content_texture.h"
#include "../content/block_path.h"
#include "effect_registers.h"
#include "material_registers.h"
#include "packed_programs.h"
#include "d3d9_bridge.h"
#include "graphics_descriptor.h"
#include "d3d9_inventory.h"
#include "buffer_bindings.h"
#include "state_update.h"
#include "draw_range.h"
#include "surface_transfer.h"
#include "../scene/model_upload.h"
#include "../scene/submission.h"
#include "../scene/material_batch.h"
#include "group_geometry.h"
#include "../scene/post_gate.h"
#include "../render/reflection_mode.h"
#include "../scene/coverage.h"

#include "backend_compat.h"
#include "../compat/command_queue.h"
#include "object_snapshot.h"
#include "pass_audit.h"
#include "material_sampling.h"
#include "../render/resource_bindings.h"
#include "../render/row_upload.h"
#include "../render/command_payload.h"
#ifdef FO2_METAL
#include "guest_runtime.h"
#include "../render/ray_only_scope.h"
extern "C" int fo2OffcameraRayOnlyDraw();
#endif
#include "runtime_log.h"
#include "dxt_shadow.h"
#ifndef FO2_METAL
#include "vertex_formats.h"
#endif
#include <algorithm>
#include <map>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <cstring>
#include <stdexcept>
#ifdef __ANDROID__
#include <android/native_window.h>
#endif
#include <atomic>
#include <chrono>
#include <thread>
#include <mutex>
#include <cstdlib>
#include <unistd.h>

#include "../render/commands.h"
using namespace fo2guest::gfx;
extern "C" void fo2MetalSetWindow(ANativeWindow* window);
extern "C" void fo2MetalSetRenderSize(uint32_t width,uint32_t height);

void setD3D9RenderSize(unsigned width,unsigned height){
    fo2MetalSetRenderSize(width,height);
}
namespace rt{void forgetBufferShadow(uint32_t address);void forgetTextureLocks(uint32_t address);}  // d3d9_render_thread.inc (R36S)
namespace {
constexpr uint32_t methodBase=0x7e000000;
enum class Kind:uint32_t {D3D9=1,Device=2,Texture=3,Cube=4,Surface=5,VertexBuffer=6,IndexBuffer=7,
    VertexShader=8,PixelShader=9,Declaration=10,StateBlock=11,Query=12,SwapChain=13,VolumeTexture=14,Volume=15};
struct Object {GraphicsObject* native;Kind kind;uint32_t references=1;CompressedView compressed;uint32_t parent=0;uint32_t children=0;
    // Typed pointers borrow the single storage reference held for this handle.
    std::shared_ptr<void> owner;
    BackendGeometry* geometry=nullptr;
    fo2render::StateSnapshot* snapshot=nullptr;
    BackendPipelineResource* pipeline=nullptr;
    BackendSurface* surface=nullptr;
    BackendTexture* texture=nullptr;
    fo2render::PixelTarget pixels;
    struct { uint32_t guest=0,offset=0,size=0,flags=0; } staging;
    const void* identity() const {
        if (owner) return owner.get();
        if (texture) return texture;
        if (surface) return surface;
        if (pipeline) return pipeline;
        return native;
    }
    uint32_t descriptor=0;
    uint64_t serial=0;  // unique per created guest object: a handle reused by a new object gets a new serial
};
std::recursive_mutex objectsMutex;
std::unordered_map<uint32_t,Object> objects;
// Bumped when a guest handle is retired: only then can a cached handle -> object entry (game-thread lookup caches,
// redundant-call filter, HUD recording) name something else. Creating objects does not invalidate anything (the
// game creates and releases dynamic buffers every frame; each bump used to empty every cache).
std::atomic<uint64_t> handlesRetiredEpoch{0};
uint64_t nextObjectSerial=1;            // under objectsMutex
std::map<const void*,uint32_t> addresses;
// Updated under objectsMutex. The player audit counts newly published handles,
// including reacquisition of still-bound resources after a previous release.
struct StorageAudit {
    unsigned textures=0,cubes=0,surfaces=0,programs=0,layouts=0,blocks=0,geometry=0,legacy=0;
    void add(const Object& o) {
        if (o.kind==Kind::D3D9 || o.kind==Kind::Device) return;
        if (!o.owner) { ++legacy; return; }
        if (o.geometry) ++geometry;
        else if (o.texture) ++(o.kind==Kind::Cube ? cubes : textures);
        else if (o.surface) ++surfaces;
        else if (o.snapshot) ++blocks;
        else if (o.pipeline) ++(o.kind==Kind::Declaration ? layouts : programs);
    }
} storageAudit;
void* guestBase;
uint32_t (*allocateGuest)(uint32_t);
void (*freeGuest)(uint32_t);
std::atomic<ANativeWindow*> hostWindow{nullptr};
void* pointer(uint32_t address){return address?static_cast<uint8_t*>(guestBase)+address:nullptr;}
void write(uint32_t address,uint32_t value){if(!address)throw std::runtime_error("Null D3D9 output");std::memcpy(pointer(address),&value,4);}
// Guest heap reuse is independent of the global publication order. Keep
// the count across releases, including changes of kind. At most one four-byte
// allocation per million publications stays reserved until guest shutdown.
constexpr uint32_t descriptorLimit=1u<<20;
std::unordered_map<uint32_t,uint32_t> descriptorUses; // under objectsMutex
static void releaseDescriptor(uint32_t address) {
    if (descriptorUses.at(address)==descriptorLimit) write(address,0);
    else freeGuest(address);
}
static void resetDescriptors() {
    for (const auto& entry:descriptorUses)
        if (entry.second==descriptorLimit && !objects.count(entry.first)) freeGuest(entry.first);
    descriptorUses.clear();
}
static uint32_t publish(Object object) {
    auto* native=object.native;
    const auto kind=object.kind;
    const auto identity=object.identity();
    if (!identity) return 0;
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    // Create/Get return an owned reference. Keep one per
    // live handle even when the game acquires the same interface again.
    auto previous=addresses.find(identity);
    if(previous!=addresses.end()){
        const auto handle=previous->second;
        ++objects.at(handle).references;
        if (native) native->release();
        return handle;
    }
    const auto guestObject=allocateGuest(sizeof(uint32_t));
    if (!guestObject) {
        if (native) native->release();
        throw std::bad_alloc();
    }
    auto& uses=descriptorUses[guestObject];
    if (uses>=descriptorLimit) throw std::logic_error("Reissued exhausted graphics address");
    // Spread first-use values across addresses. Addition modulo 2^20
    // permutes the generations at any one address without repetition.
    const auto generation=((guestObject>>2)*0x9e3779b1u + uses++) & (descriptorLimit-1);
    Object& created=objects.emplace(guestObject,std::move(object)).first->second;
    created.serial=nextObjectSerial++;
    created.descriptor=fo2_descriptor(uint32_t(kind),generation);
    write(guestObject,created.descriptor);
    if (created.texture) {
        created.compressed.texture=created.texture->guestDXT;
        created.pixels={backendRetain(created.texture),0,0};
        auto image=backendImage(created.texture);
        if (image && !image->depth) fo2scene::resources.publishImage(guestObject,image,kind==Kind::Cube);
    }
    if (created.surface) created.pixels=backendSurfacePixels(created.surface);
    if (fo2scene::tracking() && created.geometry) fo2scene::resources.retire(guestObject);
    storageAudit.add(created);
    addresses.emplace(identity,guestObject);
    return guestObject;
}
static uint32_t wrap(GraphicsObject* native,Kind kind) {
    if (!native) return 0;
    Object object{native,kind};
    if (kind==Kind::Texture || kind==Kind::Cube) object.texture=backendTexture(native);
    if (kind==Kind::Surface) object.surface=backendSurface(native);
    return publish(std::move(object));
}
static uint32_t publishGeometry(std::shared_ptr<BackendGeometry> storage) {
    if (!storage) return 0;
    Object object{nullptr,storage->indexBytes ? Kind::IndexBuffer : Kind::VertexBuffer};
    object.geometry=storage.get();
    object.owner=std::move(storage);
    return publish(std::move(object));
}
static uint32_t publishTexture(std::shared_ptr<BackendTexture> storage) {
    if (!storage) return 0;
    Object object{nullptr,backendImage(storage.get())->faces==6 ? Kind::Cube : Kind::Texture};
    object.texture=storage.get();
    object.owner=std::move(storage);
    return publish(std::move(object));
}
static uint32_t publishSurface(std::shared_ptr<BackendSurface> storage) {
    if (!storage) return 0;
    Object object{nullptr,Kind::Surface};
    object.surface=storage.get();
    object.owner=std::move(storage);
    return publish(std::move(object));
}
static uint32_t publishProgram(std::shared_ptr<BackendPipelineResource> storage) {
    using F=fo2render::StateField;
    if (!storage) return 0;
    Object object{nullptr,storage->field==F::Declaration ? Kind::Declaration :
                          storage->field==F::VertexProgram ? Kind::VertexShader : Kind::PixelShader};
    object.pipeline=storage.get();
    object.owner=std::move(storage);
    return publish(std::move(object));
}
static uint32_t publishSnapshot(std::shared_ptr<fo2render::StateSnapshot> storage) {
    Object object{nullptr,Kind::StateBlock};
    object.snapshot=storage.get();
    object.owner=std::move(storage);
    return publish(std::move(object));
}
static uint32_t createGeometryHandle(bool index,uint32_t bytes,uint32_t usage,uint32_t format) {
    if (index && format!=D3DFMT_INDEX16 && format!=D3DFMT_INDEX32) return 0;
    const unsigned width=index ? (format==D3DFMT_INDEX16 ? 2 : 4) : 0;
    return publishGeometry(backendAllocateGeometry(bytes,width,(usage&D3DUSAGE_DYNAMIC)!=0));
}
uint32_t wrapTexture(TextureHandle* texture){if(!texture)return 0;switch(texture->GetType()){case D3DRTYPE_TEXTURE:return wrap(texture,Kind::Texture);case D3DRTYPE_CUBETEXTURE:return wrap(texture,Kind::Cube);case D3DRTYPE_VOLUMETEXTURE:return wrap(texture,Kind::VolumeTexture);default:throw std::runtime_error("Unknown D3D9 base texture type");}}
template<class Release> void retireGuestObject(uint32_t address,Release release){
    std::unique_lock<std::recursive_mutex> lock(objectsMutex);
    auto found=objects.find(address);if(found==objects.end())return;
    if(found->second.references || found->second.children)return;
    const auto parent=found->second.parent;
    auto* native=found->second.native;
    auto identity=found->second.identity();
    auto owner=std::move(found->second.owner);
#if defined(NFS_R36S)
    if(found->second.kind==Kind::VertexBuffer||found->second.kind==Kind::IndexBuffer)::rt::forgetBufferShadow(address);
    if(found->second.kind==Kind::Texture)::rt::forgetTextureLocks(address);
#endif
    if (found->second.kind==Kind::Texture || found->second.kind==Kind::Cube ||
        found->second.kind==Kind::VertexBuffer || found->second.kind==Kind::IndexBuffer)
        fo2scene::resources.retire(address);
    if(found->second.staging.guest)freeGuest(found->second.staging.guest);
    releaseDescriptor(address);
    addresses.erase(identity);
    objects.erase(found);
    handlesRetiredEpoch.fetch_add(1,std::memory_order_release);
    bool lastChild=false;
    if(parent){
        auto& owner=objects.at(parent);
        lastChild=!--owner.children && !owner.references;
    }
    lock.unlock();
    release(native,std::move(owner));
    if(lastChild)retireGuestObject(parent,release);
}
void attachTextureSurface(uint32_t texture,uint32_t surface){
    if(!surface)return;
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    auto itChild=objects.find(surface);if(itChild==objects.end())return;
    auto itParent=objects.find(texture);if(itParent==objects.end())return;
    auto& child=itChild->second;
    if(!child.parent){child.parent=texture;++itParent->second.children;}
    else if(child.parent!=texture)throw std::runtime_error("D3D9 subresource changed parent");
}
// Underground 2 copies its initial depth surface from 0x870854 into the first
// render surface descriptor at 0x86e774, then releases both on device Reset.
// The copy does not call AddRef, so account for that owned descriptor here.
void retainInitialDepthDescriptor(uint32_t outputAddress,uint32_t surfaceAddress){
    if(outputAddress!=0x870854||!surfaceAddress)return;
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    auto it=objects.find(surfaceAddress);
    if(it!=objects.end()){++it->second.references;}
}
float floatValue(uint32_t bits){float value;std::memcpy(&value,&bits,4);return value;}
uint32_t floatBits(float value){uint32_t bits;std::memcpy(&bits,&value,4);return bits;}
CompressedView compressionView(uint32_t address){
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    auto found=objects.find(address);return found==objects.end()?CompressedView{}:found->second.compressed;
}
std::atomic<uint32_t> configuredBackBuffers{2};
// Launcher "Texturas comprimidas: convertir en CPU": DXT decoded to RGBA8 even when the
// driver reports BC support, for drivers whose BC sampling is broken.
std::atomic<bool> forceCpuTextures{false};
uint32_t hostBackBufferCount(uint32_t requested){
    uint32_t count=std::max(requested,configuredBackBuffers.load());
    static bool logged=false;
    if(!logged){logged=true;NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","D3D9 game back buffers %u -> host %u",requested,count);}
    return count;
}
D3DPRESENT_PARAMETERS presentation(uint32_t address){
    auto p=static_cast<const uint32_t*>(pointer(address));if(!p)throw std::runtime_error("Null D3D9 presentation parameters");
    D3DPRESENT_PARAMETERS result{};result.BackBufferWidth=p[0];result.BackBufferHeight=p[1];result.BackBufferFormat=static_cast<D3DFORMAT>(p[2]);result.BackBufferCount=hostBackBufferCount(p[3]);
    result.MultiSampleType=static_cast<D3DMULTISAMPLE_TYPE>(p[4]);result.MultiSampleQuality=p[5];result.SwapEffect=static_cast<D3DSWAPEFFECT>(p[6]);result.hDeviceWindow=hostWindow.load();
    result.Windowed=p[8];result.EnableAutoDepthStencil=p[9];result.AutoDepthStencilFormat=static_cast<D3DFORMAT>(p[10]);result.Flags=p[11];result.FullScreen_RefreshRateInHz=p[12];result.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;return result;
}
#include "d3d9_locks.inc"
bool compressedFormat(D3DFORMAT format){return format>=D3DFMT_DXT1&&format<=D3DFMT_DXT5;}
D3DFORMAT nativeTextureFormat(DeviceHandle* device,D3DFORMAT format,DWORD usage,D3DRESOURCETYPE type){
    if(!compressedFormat(format)||(usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL)))return format;
    if(forceCpuTextures.load())return D3DFMT_A8B8G8R8;
    AdapterHandle* d3d=nullptr;D3DDEVICE_CREATION_PARAMETERS parameters{};D3DDISPLAYMODE mode{};
    if(FAILED(device->GetDirect3D(&d3d)))return format;
    device->GetCreationParameters(&parameters);d3d->GetAdapterDisplayMode(parameters.AdapterOrdinal,&mode);
    HRESULT supported=d3d->CheckDeviceFormat(parameters.AdapterOrdinal,parameters.DeviceType,mode.Format,usage,type,format);d3d->release();
    return SUCCEEDED(supported)?format:D3DFMT_A8B8G8R8;
}
void describeOriginal(uint32_t address,D3DSURFACE_DESC* desc){auto view=compressionView(address);if(view.texture&&desc)desc->Format=static_cast<D3DFORMAT>(view.texture->format);}
}
void setD3D9Compatibility(bool cpuTextures,unsigned backBuffers){
    forceCpuTextures=cpuTextures;configuredBackBuffers=backBuffers<1?1u:backBuffers>3?3u:backBuffers;
}
void configureD3D9Bridge(void* base,uint32_t (*allocator)(uint32_t),void (*deallocator)(uint32_t)){
    guestBase=base;allocateGuest=allocator;freeGuest=deallocator;
}
#if defined(NFS_R36S)
namespace rt {void releaseSurfaceShadows();void stop();void runOnRenderThread(std::function<void()> fn);}
#endif
static void shutdownD3D9BridgeNow();
void shutdownD3D9Bridge(){
#if defined(NFS_R36S)
    rt::runOnRenderThread([]{shutdownD3D9BridgeNow();});rt::stop();return;
#endif
    shutdownD3D9BridgeNow();
}
static void shutdownD3D9BridgeNow(){
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    fo2scene::resources.clear();
#if defined(NFS_R36S)
    rt::releaseSurfaceShadows();
#endif
    for(auto& lock:resourceLocks)freeGuest(lock.second.guest);resourceLocks.clear();
    resetDescriptors();
    for(uint32_t kind=15;kind;--kind)for(auto it=objects.begin();it!=objects.end();){
        if(static_cast<uint32_t>(it->second.kind)!=kind){++it;continue;}
        auto& object=it->second;
        addresses.erase(object.identity());
#if defined(NFS_R36S)
        if (object.geometry) rt::forgetBufferShadow(it->first);
        if (object.kind==Kind::Texture) rt::forgetTextureLocks(it->first);
#endif
        if (object.native) object.native->release();
        if(object.staging.guest)freeGuest(object.staging.guest);
        freeGuest(it->first);
        it=objects.erase(it);
    }
    handlesRetiredEpoch.fetch_add(1,std::memory_order_release);
}
void setD3D9HostWindow(ANativeWindow* window){
    hostWindow=window;
    fo2MetalSetWindow(window);
}
#if defined(NFS_R36S)
namespace rt {void start();void runOnRenderThread(std::function<void()> fn);void stop();}
#endif
#ifdef FO2_METAL
uint32_t openGuestAdapter() {
#if defined(NFS_R36S)
    rt::start();
#endif
    // Probing an adapter needs only the guest interface. Do not start a GPU
    // session until the game has chosen its window and display parameters.
    return wrap(backendCreateGuestAdapter(),Kind::D3D9);
}
#endif

uint32_t createGuestD3D9(uint32_t sdk){
    fo2guest::inventory::record(fo2guest::inventory::Route::factory,0,0);
    (void)sdk;
    return openGuestAdapter();
}
// Log each declaration type once without pulling the Vulkan probe into Metal.
void noteVertexDeclaration(const D3DVERTEXELEMENT9* elements){
    static bool seen[32]{};
    for(unsigned i=0;elements&&i<64&&elements[i].Stream!=0xff;++i){
        unsigned type=elements[i].Type;
        if(type>=32||seen[type])continue;
        seen[type]=true;
#ifdef FO2_METAL
        static constexpr const char* names[]={
            "FLOAT1","FLOAT2","FLOAT3","FLOAT4","D3DCOLOR","UBYTE4","SHORT2","SHORT4",
            "UBYTE4N","SHORT2N","SHORT4N","USHORT2N","USHORT4N","UDEC3","DEC3N","FLOAT16_2","FLOAT16_4"
        };
        const char* name=type<std::size(names)?names[type]:"?";
#else
        const char* name="?";for(auto& entry:kD3DVertexFormats)if(entry.type==type)name=entry.name;
#endif
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","D3D9 game vertex type %s (usage %u)",name,unsigned(elements[i].Usage));
    }
}
static bool deviceResetPending=false;
extern "C" uint32_t getD3D9PresentCount();

static HRESULT querySurfaceObject(uint32_t kind,uint32_t method,const Object& object,const uint32_t* args) {
    if (method==12 || method==17) {
        auto* desc=static_cast<D3DSURFACE_DESC*>(pointer(args[method==12 ? 1 : 2]));
        auto target=object.pixels;
        if (kind!=5) target.level=args[1];
        const HRESULT status=backendDescribe(target,desc);
        if (SUCCEEDED(status)) describeOriginal(args[0],desc);
        return status;
    }
    const bool cube=kind==4;
    const auto level=args[cube ? 2 : 1],out=args[cube ? 3 : 2];
    if (!out) return D3DERR_INVALIDCALL;
    const auto address=publishSurface(backendMip(object.texture,cube ? args[1] : 0,level));
    const auto status=address ? D3D_OK : D3DERR_INVALIDCALL;
    if (address) {
        attachTextureSurface(args[0],address);
        auto view=compressionView(args[0]);
        if (cube) view.face=args[1];
        view.level=level;
        objects.at(address).compressed=view;
    }
    write(out,address);
    return status;
}

// Shared by the original ABI and lifted initialization sites. Read-only
// adapter queries run locally on Metal. Device creation stays on the FIFO.
static uint32_t adapterSetup(AdapterHandle* d3d,uint32_t method,const uint32_t* args,uint32_t* argumentCount) {
    switch(method){
        case 3:*argumentCount=2;return D3DERR_NOTAVAILABLE;
        case 4:*argumentCount=1;return d3d->GetAdapterCount();
        case 5:*argumentCount=4;return d3d->GetAdapterIdentifier(args[1],args[2],static_cast<D3DADAPTER_IDENTIFIER9*>(pointer(args[3])));
        case 6:*argumentCount=3;return d3d->GetAdapterModeCount(args[1],static_cast<D3DFORMAT>(args[2]));
        case 7:*argumentCount=5;return d3d->EnumAdapterModes(args[1],static_cast<D3DFORMAT>(args[2]),args[3],static_cast<D3DDISPLAYMODE*>(pointer(args[4])));
        case 8:*argumentCount=3;return d3d->GetAdapterDisplayMode(args[1],static_cast<D3DDISPLAYMODE*>(pointer(args[2])));
        case 9:*argumentCount=6;return d3d->CheckDeviceType(args[1],static_cast<D3DDEVTYPE>(args[2]),static_cast<D3DFORMAT>(args[3]),static_cast<D3DFORMAT>(args[4]),args[5]);
        case 10:{*argumentCount=7;auto format=static_cast<D3DFORMAT>(args[6]);auto type=static_cast<D3DRESOURCETYPE>(args[5]);
            HRESULT status=d3d->CheckDeviceFormat(args[1],static_cast<D3DDEVTYPE>(args[2]),static_cast<D3DFORMAT>(args[3]),args[4],type,format);
            if(FAILED(status)&&compressedFormat(format)&&!(args[4]&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL))&&(type==D3DRTYPE_TEXTURE||type==D3DRTYPE_CUBETEXTURE||type==D3DRTYPE_SURFACE))
                status=d3d->CheckDeviceFormat(args[1],static_cast<D3DDEVTYPE>(args[2]),static_cast<D3DFORMAT>(args[3]),args[4],type,D3DFMT_A8B8G8R8);
            return status;}
        case 11:*argumentCount=7;return d3d->CheckDeviceMultiSampleType(args[1],static_cast<D3DDEVTYPE>(args[2]),static_cast<D3DFORMAT>(args[3]),args[4],static_cast<D3DMULTISAMPLE_TYPE>(args[5]),static_cast<DWORD*>(pointer(args[6])));
        case 12:*argumentCount=6;return d3d->CheckDepthStencilMatch(args[1],static_cast<D3DDEVTYPE>(args[2]),static_cast<D3DFORMAT>(args[3]),static_cast<D3DFORMAT>(args[4]),static_cast<D3DFORMAT>(args[5]));
        case 13:*argumentCount=5;return d3d->CheckDeviceFormatConversion(args[1],static_cast<D3DDEVTYPE>(args[2]),static_cast<D3DFORMAT>(args[3]),static_cast<D3DFORMAT>(args[4]));
        case 14:*argumentCount=4;return d3d->GetDeviceCaps(args[1],static_cast<D3DDEVTYPE>(args[2]),static_cast<D3DCAPS9*>(pointer(args[3])));
        case 15:*argumentCount=2;return d3d->GetAdapterMonitor(args[1])?0xf0000300:0;
        case 16:{
            *argumentCount=7;auto p=static_cast<const uint32_t*>(pointer(args[5]));if(!p||!args[6])return D3DERR_INVALIDCALL;
            if(!hostWindow.load())throw std::runtime_error("D3D9 CreateDevice requires a host window");
            const auto parameters=presentation(args[5]);
            auto renderer=fo2render::Renderer::open(hostWindow.load());
            auto* device=backendWrapDevice(d3d,parameters,std::move(renderer));
            const HRESULT status=device ? D3D_OK : D3DERR_INVALIDCALL;
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Renderer backbuffer %ux%u device result=%08x",parameters.BackBufferWidth,parameters.BackBufferHeight,uint32_t(status));
            // Without a device the game carries on and faults later in its own
            // code (PowerVR GE8322 reports): after its retry also fails, stop
            // here with the reason instead.
            static unsigned failures=0;failures=FAILED(status)?failures+1:0;
            if(FAILED(status)&&failures<2)return status;
            if(FAILED(status))throw std::runtime_error("D3D9 CreateDevice failed: "+std::to_string(uint32_t(status)));
            write(args[6],wrap(device,Kind::Device));return status;
        }
    }
    throw std::runtime_error("Unknown adapter method");
}

static void setCompressedTexture(Object& object,std::shared_ptr<CompressedTexture> shadow) {
    if (object.texture) object.texture->guestDXT=shadow;
    object.compressed.texture=std::move(shadow);
}
static uint32_t createGuestImage(DeviceHandle* device,const uint32_t* args,bool cube) {
    const auto out=args[cube ? 6 : 7];
    if (!out || args[cube ? 7 : 8]) return D3DERR_INVALIDCALL;
    const auto width=args[1],height=cube ? width : args[2],levels=args[cube ? 2 : 3];
    const auto usage=args[cube ? 3 : 4],faces=cube ? 6u : 1u;
    const auto original=D3DFORMAT(args[cube ? 4 : 5]);
    const auto format=nativeTextureFormat(device,original,usage,cube ? D3DRTYPE_CUBETEXTURE : D3DRTYPE_TEXTURE);
    auto storage=backendAllocateTexture(device,width,height,levels,faces,usage,format,D3DPOOL(args[cube ? 5 : 6]));
    const auto address=publishTexture(storage);
    if (address && format!=original)
        setCompressedTexture(objects.at(address),std::make_shared<CompressedTexture>(
            original,width,height,backendImage(storage.get())->levels,faces));
    write(out,address);
    return address ? D3D_OK : D3DERR_INVALIDCALL;
}

static uint32_t queryGuestTarget(DeviceHandle* device,uint32_t method,const uint32_t* args) {
    const auto out=args[method==38 ? 2 : 1];
    if (!out || (method==38 && args[1])) return D3DERR_INVALIDCALL;
    const auto address=publishSurface(backendAttachment(device,method==40));
    write(out,address);
    if (method==40) retainInitialDepthDescriptor(out,address);
    return address ? D3D_OK : D3DERR_NOTFOUND;
}

static uint32_t createGuestProgram(uint32_t method,const uint32_t* args) {
    if (!args[2]) return E_POINTER;
    std::shared_ptr<BackendPipelineResource> storage;
    if (method==86) {
        auto elements=static_cast<const D3DVERTEXELEMENT9*>(pointer(args[1]));
        noteVertexDeclaration(elements);
        storage=backendAllocateDeclaration(elements);
    } else storage=backendAllocateProgram(static_cast<const DWORD*>(pointer(args[1])),method==91);
    write(args[2],publishProgram(std::move(storage)));
    return D3D_OK;
}

static uint32_t guestImageLock(Kind kind,uint32_t method,const uint32_t* args) {
    if (kind==Kind::Texture) {
        if (method==19) return lockTexture(args[0],args[1],args[2],static_cast<const RECT*>(pointer(args[3])),args[4]);
        return finishPixels(args[0],args[1]);
    }
    if (method==13) return lockSurface(args[0],args[1],static_cast<const RECT*>(pointer(args[2])),args[3]);
    return finishPixels(args[0],0);
}

// A cube parent may receive another Release while acquired faces keep it alive.
static uint32_t releaseGuest(uint32_t handle) {
    auto& object=objects.at(handle);
    if (!object.references) {
        if (object.children) return 0;
        throw std::runtime_error("Release without owned guest reference");
    }
    const auto remaining=--object.references;
    if (!remaining) {
        if (!resourceLocks.empty()) abandonGuestMappings(handle);
        retireGuestObject(handle,[](GraphicsObject* p,auto){if (p) p->release();});
    }
    return remaining;
}

static uint32_t createPlainSurface(DeviceHandle* device,const uint32_t* args) {
    if (!args[5] || args[6]) return D3DERR_INVALIDCALL;
    auto handle=publishSurface(backendPlainSurface(device,args[1],args[2],D3DFORMAT(args[3]),D3DPOOL(args[4])));
    write(args[5],handle);
    return handle ? D3D_OK : D3DERR_INVALIDCALL;
}

static fo2scene::Snapshot trackGeometry(uint32_t handle,BackendGeometry* storage,
                                       uint32_t offset,const void* bytes,uint32_t count,bool discard) {
    if (!storage || !fo2scene::tracking()) return {};
    fo2content::Pack* pack=nullptr;
    bool verify=false;
#ifdef __APPLE__
    if (!storage->dynamic && storage->indexBytes!=4) {
        pack=&fo2content::assets();
        verify=fo2content::verify();
    }
#endif
    return fo2scene::uploadModel(fo2scene::resources,pack,verify,handle,storage->indexBytes!=0,
                                 storage->size,offset,bytes,count,discard,storage->dynamic);
}


// The synchronous ABI uses private staging too. Never publish a pointer
// into render storage or change its revision until a write is committed.
static uint32_t bufferAccess(uint32_t kind,uint32_t method,Object& object,const uint32_t* args) {
    auto* storage=object.geometry;
    auto& span=object.staging;
    if (!storage) return D3DERR_INVALIDCALL;
    if (method==11) {
        const auto offset=args[1],flags=args[4];
        if (span.guest || !args[3] || offset>storage->size ||
            ((flags&D3DLOCK_READONLY) && (flags&D3DLOCK_DISCARD))) return D3DERR_INVALIDCALL;
        const auto size=args[2] ? args[2] : storage->size-offset;
        if (size>storage->size-offset) return D3DERR_INVALIDCALL;
        const auto guest=allocateGuest(size ? size : 1);
        if (!guest) return D3DERR_INVALIDCALL;
        if (flags&D3DLOCK_DISCARD) std::memset(pointer(guest),0,size);
        else if (!storage->readRange(offset,pointer(guest),size)) {
            freeGuest(guest);
            return D3DERR_INVALIDCALL;
        }
        span={guest,offset,size,flags};
        write(args[3],guest);
        return D3D_OK;
    }
    if (!span.guest) return D3DERR_INVALIDCALL;
    if (!(span.flags&D3DLOCK_READONLY)) {
        const bool replace=span.flags&D3DLOCK_DISCARD;
        auto* bytes=pointer(span.guest);
        if (!storage->upload(span.offset,bytes,span.size,replace)) return D3DERR_INVALIDCALL;
        trackGeometry(args[0],storage,span.offset,bytes,span.size,replace);
    }
    freeGuest(span.guest);
    span={};
    return D3D_OK;
}

#include "d3d9_render_thread.inc"
#ifdef __APPLE__
#include "texture_path.inc"
#endif

#ifdef FO2_METAL
static HRESULT captureGameFrame(DeviceHandle* device,BackendSurface* target) {
    return backendReadBackBuffer(device,target) ? D3D_OK : D3DERR_INVALIDCALL;
}

static HRESULT encodeGameBitmap(BackendSurface* surface,const fo2guest::BitmapRect* crop,
                                std::vector<uint8_t>& out) {
    if (!surface) return D3DERR_INVALIDCALL;
    auto pixels=backendSurfacePixels(surface);
    D3DSURFACE_DESC desc{};
    if (FAILED(backendDescribe(pixels,&desc)) || desc.Format!=D3DFMT_A8R8G8B8)
        return D3DERR_INVALIDCALL;
    D3DLOCKED_RECT lock{};
    std::unique_ptr<GuestPixelMapping> mapping;
    auto status=backendMap(pixels,&lock,nullptr,D3DLOCK_READONLY,mapping);
    if (FAILED(status)) return status;
    const auto ok=fo2guest::surfaceBitmap(lock.pBits,desc.Width,desc.Height,lock.Pitch,crop,out);
    return SUCCEEDED(mapping->finish()) && ok ? D3D_OK : D3DERR_INVALIDCALL;
}
#endif
#ifdef FO2_IOS
void d3d9QueueCarProbeCamera(const fo2render::CarProbeCamera& camera) {
    if (!rt::enabled) {
        fo2render::setCarProbeCamera(camera);
        return;
    }
    rt::Cmd command{};
    command.op = rt::OpCarProbeCamera;
    command.p0 = rt::copyData(&camera, sizeof(camera));
    rt::push(command);
}
#endif
#ifdef FO2_METAL
static bool writableGeometry(uint32_t handle,const Object& obj,uint32_t offset,uint32_t bytes) {
    if (obj.staging.guest || offset>obj.geometry->size || bytes>obj.geometry->size-offset) return false;
    const auto it=rt::bufferShadows.find(handle);
    return it==rt::bufferShadows.end() || (!it->second.locked && !it->second.temp);
}

bool fo2GroupBuffer(uint32_t handle,bool index,uint32_t offset,uint32_t bytes) {
    auto* obj=rt::geometryBinding(index,handle);
    return obj && (!bytes || writableGeometry(handle,*obj,offset,bytes));
}

// A complete producer write needs no mapped guest pointer. Keep any existing
// mapping coherent for later reads, and let the FIFO own the submitted bytes.
bool fo2UploadGroupGeometry(uint32_t handle,uint32_t offset,const void* source,uint32_t bytes,bool discard) {
    if (!rt::enabled || rt::recordingBlock || !source || !bytes) return false;
    auto* obj=rt::cachedObject(handle);
    if (!obj || !obj->geometry || !writableGeometry(handle,*obj,offset,bytes) ||
        (obj->kind!=Kind::VertexBuffer && obj->kind!=Kind::IndexBuffer)) return false;
    auto* storage=obj->geometry;
    auto& mirror=rt::bufferShadows[handle];
    mirror.size=storage->size;
    mirror.touched=true;
    if (mirror.guest) {
        auto* base=static_cast<uint8_t*>(pointer(mirror.guest));
        if (discard) {
            const auto cleared=mirror.written.discard(base);
            if (auto* s=fo2render::geometryMetrics()) s->guestZero+=cleared;
        }
        std::memmove(base+offset,source,bytes);
        mirror.written.include(offset,bytes);
    }
    rt::BufferShadow span;
    span.offset=offset;
    span.lockSize=bytes;
    span.flags=discard ? D3DLOCK_DISCARD : 0;
    auto pin=trackGeometry(handle,storage,offset,source,bytes,discard);
    rt::queueBufferUpload(storage,span,source,std::move(pin));
    ++rt::resourceStats.groupWrites;
    return true;
}

void fo2SetMaterialTexture(std::shared_ptr<BackendTexture>& current,uint32_t handle) {
    auto* entry=handle ? rt::cachedObject(handle) : nullptr;
    auto* storage=entry ? entry->texture : nullptr;
    if (handle && !storage) throw std::runtime_error("Invalid material texture");
    if (storage==current.get()) return;
    // Already submitted fields borrow the old texture through this arena.
    // A group can already borrow the old texture while the ring is empty.
    if (current && (rt::pendingPass.pass || !rt::groupPages[rt::arenaIndex].empty() ||
                    rt::head.load()!=rt::tail.load()))
        rt::texturePins[rt::arenaIndex].push_back(std::move(current));
    current=backendRetain(storage);
}

uint64_t fo2SubmitSurface(uint32_t method,const uint32_t* args);

// Drive the guest lock selector with a live worker, including a command
// submitted between lock and unlock. A mapped surface must reject that
// command. A shadow lock leaves the previous committed pixels readable.
static void checkGuestSurfaceOrdering(const fo2render::PixelTarget& target,bool child) {
    static uint32_t guest[4096],next,live;
    next=16;live=0;
    guestBase=guest;
    allocateGuest=[](uint32_t bytes){
        auto at=next;
        next+=bytes;
        if(next>sizeof guest)throw std::runtime_error("Surface test guest allocator exceeded");
        ++live;
        return at;
    };
    freeGuest=[](uint32_t){--live;};
    struct Restore { ~Restore(){guestBase=nullptr;allocateGuest=nullptr;freeGuest=nullptr;} } restore;
    auto texture=std::static_pointer_cast<BackendTexture>(target.storage);
    const auto parent=child ? publishTexture(texture) : 0;
    const auto handle=publishSurface(backendMip(texture.get(),0,0));
    if (child) attachTextureSurface(parent,handle);
    const auto out=allocateGuest(8);
    const uint32_t args[]={handle,out,0,0};
    const auto* setting=std::getenv("FO2_ASYNC_SURFACE_LOCKS");
    const bool shadow=child && !(setting && setting[0]=='0');
    uint32_t previous=0;
    rt::submitFunction([&]{
        uint32_t data[16]{};
        if (!target.read(data,sizeof data,16)) throw std::runtime_error("Missing surface baseline");
        previous=data[0];
    },false);
    for (unsigned i=1;i<=64;++i) {
        if (fo2SubmitSurface(13,args)!=(uint64_t(16)<<32) || guest[out/4]!=16 ||
            bool(rt::surfaceShadows.count(handle))!=shadow)
            throw std::runtime_error("Guest surface lock route failed");
        write(guest[out/4+1],i);
        rt::SyncSlot probe;
        bool readable=false;
        uint32_t before[16]{};
        probe.fn=[&]{readable=target.read(before,sizeof before,16);};
        rt::Cmd cmd{};
        cmd.op=rt::OpFunction;
        cmd.sync=&probe;
        rt::push(cmd,true);
        const auto result=fo2SubmitSurface(14,args);
        rt::waitDone([&]{return probe.done.load(std::memory_order_acquire);});
        if (probe.error) std::rethrow_exception(probe.error);
        if (result!=(uint64_t(4)<<32) || readable!=shadow || (shadow && before[0]!=previous))
            throw std::runtime_error("Guest surface unlock overtook queued read");
        rt::submitFunction([&]{
            uint32_t data[16]{};
            if (!target.read(data,sizeof data,16) || data[0]!=i)
                throw std::runtime_error("Guest surface write lost");
        },false);
        previous=i;
    }
    if (parent) {
        // Abort with a live shadow or a native mapping and no further Present.
        if (fo2SubmitSurface(13,args)!=(uint64_t(16)<<32))
            throw std::runtime_error("Missing final surface lock");
        rt::runOnRenderThread(shutdownD3D9BridgeNow);
    } else {
        const auto token=objects.at(handle).descriptor;
        if (fo2SubmitSurface(13,args)!=(uint64_t(16)<<32) || !hasGuestMapping(handle) ||
            fo2ResourceRef(handle,true))
            throw std::runtime_error("Mapped final release bypassed worker");
        rt::runOnRenderThread([&]{releaseGuest(handle);});
        // Recreate exactly the same view at the same guest address.
        const auto resume=next;
        next=handle;
        const auto recycled=publishSurface(backendMip(texture.get(),0,0));
        next=resume;
        if (recycled!=handle || objects.at(handle).descriptor==token ||
            uint32_t(fo2SubmitSurface(14,args))!=uint32_t(D3DERR_INVALIDCALL) ||
            fo2SubmitSurface(13,args)!=(uint64_t(16)<<32) || fo2SubmitSurface(14,args)!=(uint64_t(4)<<32) ||
            releaseGuest(handle))
            throw std::runtime_error("Recycled surface inherited a mapping");
    }
    if (live!=1 || !resourceLocks.empty() || !rt::surfaceShadows.empty() || !objects.empty())
        throw std::runtime_error("Guest shutdown retained surface storage");

    // A malformed mip fails before publication, after the guest lock has
    // been removed. Neither a FIFO pin nor a guest allocation may remain.
    const auto image=publishTexture(texture);
    objects.at(image).compressed.texture=std::make_shared<CompressedTexture>(D3DFMT_DXT1,4,4,1,1);
    const auto key=lockKey(image,0);
    rt::texLocks[key]={allocateGuest(4),4,4,1,4};
    const auto head=rt::head.load();
    try {
        rt::endMipWrite(image,0);
        throw std::runtime_error("Truncated mip accepted");
    } catch (const std::runtime_error& error) {
        if (std::strcmp(error.what(),"Incomplete DXT level upload")) throw;
    }
    releaseGuest(image);
    freeGuest(out);
    if (live || rt::texLocks.count(key) || !rt::pendingMips.empty() || rt::pendingMipBytes || head!=rt::head.load())
        throw std::runtime_error("Rejected mip retained guest memory or published a command");
    std::printf("[Metal check] Guest surface ordering passed child=%d shadow=%d\n",child,shadow);
}

// Exercise actual FIFO ownership with a CPU-backed 4x4 RGBA level. Expected
// failures run inside a sync slot so the normal fatal stop policy stays intact.
void fo2CheckPixelOrderingCPU(fo2render::PixelTarget target) {
    if (rt::running || rt::queue || rt::enabled || guestBase || !objects.empty() || !resourceLocks.empty())
        throw std::runtime_error("Expected idle guest and render FIFO");
    std::weak_ptr<fo2render::PixelStorage> owner=target.storage;
    uint8_t bytes[64]={},out[64]={};
    const fo2render::PixelUpload pixels{bytes,sizeof bytes,16,4,16};
    for (unsigned round=0;round<2;++round) {
        rt::start();
        struct Stop { ~Stop(){rt::stop();} } stop;
        checkGuestSurfaceOrdering(target,round!=0);
        for (unsigned i=1;i<=128;++i) {
            bytes[0]=uint8_t(i);
            rt::Cmd cmd{};
            cmd.op=i%2 ? rt::OpTexUpload : rt::OpSurfaceUpload;
            cmd.p0=bytes;
            cmd.a[1]=64;cmd.a[2]=16;cmd.a[3]=4;cmd.a[4]=16;
            rt::pushUpload(cmd,std::make_unique<fo2render::PixelTarget>(target));
            rt::submitFunction([&]{
                std::unique_ptr<GuestPixelMapping> mapping;
                D3DLOCKED_RECT lock{};
                if (FAILED(backendMap(target,&lock,nullptr,D3DLOCK_READONLY,mapping)) ||
                    *static_cast<uint8_t*>(lock.pBits)!=i || target.upload(pixels) ||
                    target.read(out,sizeof out,16) || FAILED(mapping->finish()) ||
                    !target.read(out,sizeof out,16) || out[0]!=i)
                    throw std::runtime_error("Mapped mip ordering failed");
            },false);
        }
        // Reject both raw and decoded writes while the target is mapped.
        rt::submitFunction([&]{
            std::unique_ptr<GuestPixelMapping> mapping;
            D3DLOCKED_RECT lock{};
            if (FAILED(backendMap(target,&lock,nullptr,D3DLOCK_READONLY,mapping)))
                throw std::runtime_error("Missing failure fixture mapping");
            for (auto op:{rt::OpSurfaceUpload,rt::OpTexUpload}) {
                rt::Cmd cmd{};
                cmd.op=op;
                cmd.p0=bytes;
                cmd.a[1]=64;cmd.a[2]=16;cmd.a[3]=4;cmd.a[4]=16;
                std::weak_ptr<CompressedTexture> lifetime;
                if (op==rt::OpTexUpload) {
                    cmd.a[1]=8;
                    auto shadow=std::make_shared<CompressedTexture>(D3DFMT_DXT1,4,4,1,1);
                    lifetime=shadow;
                    auto job=rt::prepareDecode(cmd,target,std::move(shadow),true);
                    rt::decodePool.submit(job.get());
                    cmd.obj2=job.release();
                } else cmd.obj=new fo2render::PixelTarget(target);
                try { rt::exec(cmd); }
                catch (const std::runtime_error& error) {
                    if (!lifetime.expired() || std::strcmp(error.what(),op==rt::OpTexUpload ?
                        "Invalid decoded texture upload" : "Invalid pixel upload target")) throw;
                    continue;
                }
                throw std::runtime_error("Mapped write succeeded");
            }
        },false);
        if (target.storage.use_count()!=1) throw std::runtime_error("Upload retained its target");

        // Stop without an intervening fence. The queue owns every shadow
        // until its decoder and upload have both finished.
        const bool threaded=rt::decodePool.enabled();
        std::weak_ptr<CompressedTexture> pending;
        for (unsigned i=0;i<128;++i) {
            rt::Cmd cmd{};
            cmd.op=rt::OpTexUpload;
            cmd.p0=bytes;
            cmd.a[1]=8;
            auto shadow=std::make_shared<CompressedTexture>(D3DFMT_DXT1,4,4,1,1);
            pending=shadow;
            rt::pushUpload(cmd,rt::prepareDecode(cmd,target,std::move(shadow),threaded));
        }
        rt::stop();
        if (!pending.expired() || target.storage.use_count()!=1 || !rt::decodePool.idle())
            throw std::runtime_error("Stop retained decoder threads or uploads");
        if (threaded) {
            // Join before finish so the worker must decode this invalid job
            // instead of letting the caller steal it from the queue.
            rt::Cmd cmd{};
            cmd.a[1]=8;
            cmd.p0=bytes;
            auto shadow=std::make_shared<CompressedTexture>(D3DFMT_DXT1,4,4,1,1);
            auto job=rt::prepareDecode(cmd,target,std::move(shadow),true);
            job->size=4;
            rt::DecodePool pool;
            pool.enabled();
            pool.submit(job.get());
            pool.stop();
            try {
                pool.finish(job.get());
                throw std::runtime_error("Worker accepted truncated blocks");
            } catch (const std::invalid_argument& error) {
                if (std::strcmp(error.what(),"Invalid DXT dimensions or truncated blocks")) throw;
            }
        }
        std::printf("[Metal check] Drained 128 DXT uploads, threaded=%d, worker pool stopped\n",threaded);
    }
    target={};
    if (!owner.expired() || rt::queue || rt::enabled || rt::worker.joinable())
        throw std::runtime_error("Render FIFO retained resources after restart");
    std::puts("[Metal check] CPU mapped uploads, rejection cleanup and FIFO restart passed");
}
void fo2CheckMetalDXTUploadCPU(fo2render::PixelTarget target){
    const uint8_t red[]={0,248,0,0,0,0,0,0};
    auto shadow=std::make_shared<CompressedTexture>(D3DFMT_DXT1,4,4,1,1);
    std::weak_ptr<CompressedTexture> lifetime=shadow;
    rt::Cmd upload{};
    upload.op=rt::OpTexUpload;
    upload.a[1]=sizeof red;
    upload.p0=rt::copyData(red,sizeof red);
    upload.obj2=rt::prepareDecode(upload,std::move(target),shadow,false).release();
    shadow.reset();
    if(lifetime.expired())throw std::runtime_error("DXT shadow retired before upload");
    rt::exec(upload);
    if(!lifetime.expired())throw std::runtime_error("DXT shadow retained after upload");
}
uint32_t fo2QueueBufferBinding(uint32_t,bool,uint32_t,uint32_t);
uint32_t fo2QueueMaterialBatch(uint32_t,const fo2scene::MaterialBatch&,const fo2guest::DriverPalette*);
bool fo2QueueState(uint32_t,const uint32_t*);
bool fo2QueueBlock(uint32_t,const uint32_t*);
// Drive the producer and consumer separately to guarantee that the guest
// retires its blocks before any of the recorded commands are consumed.
void fo2CheckMetalBridgeState(DeviceHandle* device){
    if(rt::running || rt::enabled || !objects.empty() || rt::queue || guestBase)
        throw std::runtime_error("State queue check requires an idle bridge");
    static uint32_t guest[1024],next;
    next=16;
    guestBase=guest;
    allocateGuest=[](uint32_t bytes){
        auto at=next;next+=bytes;
        if(next>sizeof guest)throw std::runtime_error("State test guest allocator exceeded");
        return at;
    };
    freeGuest=[](uint32_t){};
    rt::queue=new rt::Cmd[rt::queueSize];
    rt::head=0;rt::tail=0;
    device->retain();
    auto handle=wrap(device,Kind::Device);
    auto call=[](uint32_t kind,uint32_t method,uint32_t self,uint32_t a=0,uint32_t b=0,uint32_t c=0){
        uint32_t args[10]={self,a,b,c},count=0,result=0;
        if(!rt::tryDeferImpl(kind,method,args,&count,&result) || !count)
            throw std::runtime_error("Unexpected synchronous state dispatch");
        return result;
    };
    auto consume=[]{
        rt::flushMaterialWrites();
        while(rt::tail!=rt::head){
            auto i=rt::tail.load();
            rt::exec(rt::queue[i]);rt::tail=i+1;
        }
    };
    const auto out=allocateGuest(4);
    // Device references used to bypass the common reference path.
    if (call(2,1,handle)!=2 || call(2,2,handle)!=1 || rt::head!=rt::tail)
        throw std::runtime_error("Device reference changed the command stream");
    {
        uint32_t args[10]={handle},words=0;
        if (finishGuestGraphics(methodBase+2*4096+82*16,args,&words)!=uint32_t(D3DERR_INVALIDCALL) ||
            words!=7 || rt::head!=rt::tail)
            throw std::runtime_error("Rejected draw retried or lost stack cleanup");
    }
    DWORD previous=0;
    if (!backendReadState(backendCommandContext(device),{fo2render::StateField::Raster,0,D3DRS_CULLMODE},&previous))
        throw std::runtime_error("Initial cull state unavailable");
    call(2,57,handle,D3DRS_CULLMODE,D3DCULL_NONE);
    call(2,60,handle);
    if(call(2,60,handle)!=uint32_t(D3DERR_INVALIDCALL))
        throw std::runtime_error("Nested state block accepted");
    call(2,57,handle,D3DRS_CULLMODE,D3DCULL_NONE);
    call(2,69,handle,0,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);
    call(2,58,handle,D3DRS_CULLMODE,out);
    if(guest[out/4]!=D3DCULL_NONE || rt::head!=4)
        throw std::runtime_error("Recording skipped a masked setter or lost active state");
    call(2,61,handle,out);
    const auto block=guest[out/4];
    if (objects.at(block).native || !objects.at(block).snapshot || !objects.at(block).owner)
        throw std::runtime_error("State block did not retain its native snapshot");
    call(2,57,handle,D3DRS_CULLMODE,D3DCULL_CW);
    call(2,59,handle,D3DSBT_ALL,out);
    const auto snapshot=guest[out/4];
    call(11,5,block);
    call(11,2,block);
    consume();
    if(call(2,58,handle,D3DRS_CULLMODE,out) || guest[out/4]!=D3DCULL_NONE ||
       call(2,68,handle,0,D3DSAMP_ADDRESSU,out) || guest[out/4]!=D3DTADDRESS_CLAMP ||
       call(2,95,handle,256,out,1)!=uint32_t(D3DERR_INVALIDCALL))
        throw std::runtime_error("Native state block readback failed");
    call(11,5,snapshot);
    call(11,2,snapshot);
    consume();
    if(call(2,58,handle,D3DRS_CULLMODE,out) || guest[out/4]!=D3DCULL_CW ||
       objects.size()!=1 || !rt::blockViewports.empty())
        throw std::runtime_error("State snapshot ordering or retirement failed");
    {
        const auto start=rt::head.load();
        const auto data=allocateGuest(16);
        const float row[4]={1,2,3,4};
        std::memcpy(pointer(data),row,sizeof row);
        call(2,57,handle,D3DRS_CULLMODE,D3DCULL_NONE);
        call(2,109,handle,1,data,1);
        std::memset(pointer(data),0,sizeof row);
        if (rt::head!=start || !rt::pendingPass.pass || rt::pendingPass.pass->count!=2)
            throw std::runtime_error("Material field published before pass boundary");
        call(2,60,handle); // Recording is a barrier even inside an effect evaluator.
        if (rt::head!=start+2 || rt::queue[start].op!=rt::OpMaterialPass ||
            rt::queue[start+1].op!=rt::OpStateBlock)
            throw std::runtime_error("Material pass ordering failed");
        call(2,61,handle,out);
        call(11,2,guest[out/4]);
        consume();
        rt::forgetShadow(); // Read back from the consumer, not the producer cache.
        if (call(2,110,handle,1,data,1) || std::memcmp(pointer(data),row,sizeof row) ||
            call(2,58,handle,D3DRS_CULLMODE,out) || guest[out/4]!=D3DCULL_NONE)
            throw std::runtime_error("Material pass lost copied constants or raster state");
        call(2,57,handle,D3DRS_CULLMODE,D3DCULL_CW);
        std::memset(pointer(data),0,sizeof row);
        call(2,109,handle,1,data,1);
        consume();
        // The next state must observe the material writes first. Reuse
        // producer scratch before consuming either queued command.
        auto* context=backendCommandContext(device);
        const auto first=rt::head.load();
        using F=fo2render::StateField;
        for (unsigned i=0;i<2;++i) {
            rt::prepareMaterialWrites(context);
            rt::publishState({F::Raster,0,D3DRS_CULLMODE,i ? D3DCULL_CCW : D3DCULL_NONE},context);
            rt::Cmd next{};
            next.op=rt::OpStateUpdate;
            next.context=context;
            next.store(fo2render::StateUpdate{F::Raster,0,D3DRS_CULLMODE,D3DCULL_CW});
            rt::push(next);
        }
        if (rt::head!=first+(rt::compactMaterials ? 2 : 4))
            throw std::runtime_error("Wrong material FIFO publication count");
        if (rt::compactMaterials) {
            const auto& a=rt::queue[first];
            const auto& b=rt::queue[first+1];
            if (a.materialCount!=1 || b.materialCount!=1 || a.material[0].value!=D3DCULL_NONE ||
                b.material[0].value!=D3DCULL_CCW)
                throw std::runtime_error("Queued material fields changed before consumption");
        }
        consume();
        DWORD result=0;
        if (!backendReadState(context,{F::Raster,0,D3DRS_CULLMODE},&result) || result!=D3DCULL_CW)
            throw std::runtime_error("Queued material prefix ordering failed");
        std::puts("[Metal check] Material payload lifetime, prefix order and recording barrier passed");
    }
    auto vb=createGeometryHandle(false,64,D3DUSAGE_DYNAMIC,0);
    {
        const auto before=rt::head.load();
        const uint32_t textures[]={vb,0,0,0};
        const float* w=nullptr;
        auto& shadow=*rt::shadow;
        const auto stride=shadow.buffers.streams[0].stride;
        const auto valid=shadow.vscValid[3];
        float saved[4];
        std::memcpy(saved,shadow.vsc[3],sizeof saved);
        shadow.buffers.streams[0].stride=32;
        shadow.vscValid[3]=true;
        std::memset(shadow.vsc[3],0,sizeof saved);
        rt::enabled=true;
        const fo2scene::MaterialBatch batch{0,0,0,1};
        const bool ok=fo2GroupBindings(handle,0,2,textures,w) && w &&
            !fo2GroupBindings(handle,vb,0,textures,w) && !fo2GroupBindings(handle,0,1,textures,w) &&
            fo2GroupBuffer(vb,false,60,4) && !fo2GroupBuffer(vb,false,61,4) &&
            !fo2GroupBuffer(vb,true,0,0) && !fo2QueueBufferBinding(handle,true,vb,0) &&
            !fo2guest::acceptsRange(batch,32,w) && !fo2QueueMaterialBatch(handle,batch,nullptr);
        rt::enabled=false;
        shadow.buffers.streams[0].stride=stride;
        shadow.vscValid[3]=valid;
        std::memcpy(shadow.vsc[3],saved,sizeof saved);
        if (!ok || before!=rt::head.load()) throw std::runtime_error("Group preflight disagrees with queue");
        std::puts("[Metal check] Group bindings, upload bounds and orthographic refusal passed");
    }
    {
        auto& object=objects.at(vb);
        uint32_t args[]={vb,4,4,out,D3DLOCK_DISCARD};
        auto version=object.geometry->data->version;
        if (bufferAccess(6,11,object,args) || !bufferAccess(6,11,object,args))
            throw std::runtime_error("Overlapping staging ranges allowed");
        write(guest[out/4],0x12345678);
        if (object.geometry->data->version!=version || bufferAccess(6,12,object,args) ||
            !bufferAccess(6,12,object,args))
            throw std::runtime_error("Staging commit ordering failed");
        args[4]=D3DLOCK_READONLY;
        if (bufferAccess(6,11,object,args) || guest[guest[out/4]/4]!=0x12345678 ||
            bufferAccess(6,12,object,args) || object.geometry->data->version!=version+1)
            throw std::runtime_error("Staging read changed buffer version");
        args[1]=63;
        if (!bufferAccess(6,11,object,args)) throw std::runtime_error("Staging overrun accepted");
    }
    uint32_t bind[]={handle,2,vb,4,16},bindWords=0,bindStatus=0;
    if (!rt::tryDeferImpl(2,100,bind,&bindWords,&bindStatus) || bindWords!=5 || bindStatus)
        throw std::runtime_error("Native stream submission failed");
    consume();
    const auto offset=allocateGuest(4),stride=allocateGuest(4);
    uint32_t query[]={handle,2,out,offset,stride},words=0,status=0;
    if(!rt::tryDeferImpl(2,101,query,&words,&status) || words!=5 || status ||
       guest[out/4]!=vb || guest[offset/4]!=4 || guest[stride/4]!=16 ||
       objects.at(vb).references!=2 || call(2,64,handle,16,out)!=uint32_t(D3DERR_INVALIDCALL) ||
       guest[out/4]!=0)
        throw std::runtime_error("Native stream query ownership or bounds failed");
    auto* vertexStorage=objects.at(vb).geometry;
    releaseGuest(vb);
    releaseGuest(vb);
    const auto reads=rt::stateStats.reads;
    if (!rt::tryDeferImpl(2,101,query,&words,&status) || status ||
        objects.at(guest[out/4]).geometry!=vertexStorage || guest[offset/4]!=4 || guest[stride/4]!=16)
        throw std::runtime_error("Native stream query lost storage after guest retirement");
    releaseGuest(guest[out/4]);
    bind[2]=bind[3]=bind[4]=0;
    if (!rt::tryDeferImpl(2,100,bind,&bindWords,&bindStatus) || bindStatus)
        throw std::runtime_error("Native stream unbind failed");
    auto ib=createGeometryHandle(true,32,0,D3DFMT_INDEX16);
    auto* indexStorage=objects.at(ib).geometry;
    call(2,104,handle,ib);
    --objects.at(ib).references;
    rt::retireQueued(ib);
    consume();
    if (call(2,105,handle,out) || objects.at(guest[out/4]).geometry!=indexStorage ||
        rt::stateStats.reads!=reads)
        throw std::runtime_error("Native buffer query required a synchronous read");
    releaseGuest(guest[out/4]);
    call(2,104,handle,0);
    consume();
    std::puts("[Metal check] Native stream and index queries survived guest retirement without a read barrier");
    {
        const DWORD vertex[]={0xfffe0200,0x0000ffff},pixel[]={0xffff0200,0x0000ffff};
        const D3DVERTEXELEMENT9 elements[]={
            {0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},
            {1,4,D3DDECLTYPE_FLOAT2,0,D3DDECLUSAGE_TEXCOORD,1},D3DDECL_END()};
        auto roundTrip=[&](uint32_t method,const void* source,uint32_t bytes) {
            const auto input=allocateGuest(bytes);
            std::memcpy(pointer(input),source,bytes);
            const uint32_t args[]={handle,input,out};
            if (createGuestProgram(method,args) || !guest[out/4])
                throw std::runtime_error("Shader or declaration creation failed");
            const auto original=guest[out/4];
            auto* storage=objects.at(original).pipeline;
            std::memset(pointer(input),0,bytes);
            if (!storage || call(2,method+1,handle,original))
                throw std::runtime_error("Pipeline resource submission failed");
            --objects.at(original).references;
            rt::retireQueued(original);
            consume();
            const auto priorReads=rt::stateStats.reads;
            if (call(2,method+2,handle,out) || !guest[out/4] || rt::stateStats.reads!=priorReads)
                throw std::runtime_error("Missing restored pipeline interface");
            const auto restored=guest[out/4];
            auto& object=objects.at(restored);
            if (object.pipeline!=storage || call(2,method+2,handle,out) ||
                guest[out/4]!=restored || object.references!=2)
                throw std::runtime_error("Pipeline query changed storage or interface identity");
            UINT size=bytes;
            if (object.native) throw std::runtime_error("Unexpected pipeline wrapper");
            if (method==86) size/=sizeof(D3DVERTEXELEMENT9);
            auto hr=backendProgramData(object.pipeline,pointer(input),&size);
            if (method==86) size*=sizeof(D3DVERTEXELEMENT9);
            if (FAILED(hr) || size!=bytes || std::memcmp(pointer(input),source,bytes))
                throw std::runtime_error("Pipeline readback changed original bytes");
            const auto before=rt::filtered;
            if (call(2,method+1,handle,restored) || rt::filtered!=before+1)
                throw std::runtime_error("Recreated pipeline interface forced a redundant bind");
            if (method==86) {
                // A fixed layout clears the declaration even if its old wrapper is still live.
                call(2,89,handle,D3DFVF_XYZ);
                consume();
                if (call(2,88,handle,out) || guest[out/4] ||
                    call(2,90,handle,out) || guest[out/4]!=D3DFVF_XYZ)
                    throw std::runtime_error("Fixed vertex format kept a stale declaration");
                call(2,87,handle,restored);
                consume();
                if (call(2,90,handle,out) || guest[out/4])
                    throw std::runtime_error("Restored declaration kept a stale fixed format");
            }
            rt::forgetShadow();
            if (call(2,method+2,handle,out) || guest[out/4]!=restored || object.references!=3)
                throw std::runtime_error("Uncached pipeline query changed the live interface");
            object.references-=3;
            rt::retireQueued(restored);
            call(2,method+1,handle,0);
            consume();
            if (call(2,method+2,handle,out) || guest[out/4])
                throw std::runtime_error("Stale pipeline binding after unbind");
        };
        roundTrip(86,elements,sizeof elements);
        roundTrip(91,vertex,sizeof vertex);
        roundTrip(106,pixel,sizeof pixel);
        std::puts("[Metal check] FIFO vertex declaration and both shader bytecodes survived guest retirement");
    }
    for (bool cube:{false,true}) {
        TextureHandle* original=nullptr;
        if (cube) {
            CubeHandle* t=nullptr;
            backendCreateCubeTexture(device,8,2,0,D3DFMT_A8B8G8R8,D3DPOOL_MANAGED,&t);
            original=t;
        } else {
            ImageHandle* t=nullptr;
            backendCreateTexture(device,8,8,2,0,D3DFMT_A8B8G8R8,D3DPOOL_MANAGED,&t);
            original=t;
        }
        if (!original) throw std::runtime_error("Texture slot fixture creation failed");
        original->SetLOD(1);
        original->SetAutoGenFilterType(D3DTEXF_POINT);
        const auto texture=wrapTexture(original);
        auto& object=objects.at(texture);
        auto* storage=object.texture;
        std::shared_ptr<BackendTexture> selected;
        fo2SetMaterialTexture(selected,texture);
        if (selected.get()!=storage || object.references!=1)
            throw std::runtime_error("Material retained a texture interface");
        setCompressedTexture(object,std::make_shared<CompressedTexture>(D3DFMT_DXT1,8,8,2,cube ? 6 : 1));
        const auto face=cube ? 5u : 0u;
        object.compressed.texture->bytes(face,1)[0]=73;
        std::weak_ptr<CompressedTexture> shadow=object.compressed.texture;
        call(2,60,handle);
        call(2,65,handle,15,texture);
        call(2,61,handle,out);
        const auto saved=guest[out/4];
        --object.references;
        rt::retireQueued(texture);
        consume();
        if (shadow.expired() || call(2,64,handle,15,out) || guest[out/4])
            throw std::runtime_error("Recording changed live texture or lost DXT data");
        using Field=fo2render::StateField;
        const bool grouped=cube && rt::compactMaterials;
        if (grouped) rt::beginGroup(rt::commandContext);
        if (!rt::submitBinding({Field::Texture,14,0,0,selected.get()},0,rt::commandContext,true))
            throw std::runtime_error("Native material texture submission failed");
        if (grouped) {
            rt::flushMaterialWrites();
            if (rt::pendingPass.pass || rt::head!=rt::tail || rt::groupPages[rt::arenaIndex].empty())
                throw std::runtime_error("Expected unpublished group texture");
        }
        fo2SetMaterialTexture(selected,0);
        auto& pins=rt::texturePins[rt::arenaIndex];
        if (selected || pins.empty() || pins.back().get()!=storage)
            throw std::runtime_error("Replaced texture escaped its pending frame");
        if (grouped) {
            const auto first=rt::head.load();
            rt::Cmd barrier{};
            barrier.op=rt::OpStateUpdate;
            barrier.context=rt::commandContext;
            barrier.store(fo2render::StateUpdate{Field::Raster,0,D3DRS_CULLMODE,D3DCULL_CW});
            rt::push(barrier);
            rt::endGroup();
            if (rt::head!=first+2 || rt::queue[first].op!=rt::OpScene ||
                rt::queue[first].detail!=rt::ObjectScene ||
                rt::queue[first+1].op!=rt::OpStateUpdate)
                throw std::runtime_error("Group overtaken by a standalone command");
        }
        consume();
        pins.clear();
        const auto textureReads=rt::stateStats.reads;
        if (call(2,64,handle,14,out) || objects.at(guest[out/4]).texture!=storage ||
            rt::stateStats.reads!=textureReads)
            throw std::runtime_error("Texture identity changed after material replacement");
        const auto textureFiltered=rt::filtered;
        if (call(2,65,handle,14,guest[out/4]) || rt::filtered!=textureFiltered+1)
            throw std::runtime_error("Guest setter repeated a native texture bind");
        releaseGuest(guest[out/4]);
        call(2,65,handle,14,0);
        call(11,5,saved);
        call(11,2,saved);
        consume();
        if (call(2,64,handle,15,out) || !guest[out/4])
            throw std::runtime_error("Missing restored texture");
        const auto restored=guest[out/4];
        auto& bound=objects.at(restored);
        if (bound.native) throw std::runtime_error("Unexpected texture wrapper");
        auto* view=backendAcquireTexture(backendRetain(bound.texture));
        if (bound.kind!=(cube ? Kind::Cube : Kind::Texture) || bound.texture!=storage ||
            !bound.compressed.texture || bound.compressed.texture->bytes(face,1)[0]!=73 ||
            view->GetLOD()!=1 || view->GetAutoGenFilterType()!=D3DTEXF_POINT ||
            call(2,64,handle,15,out) || guest[out/4]!=restored || bound.references!=2)
            throw std::runtime_error("Texture slot identity, settings or compressed mip lost");
        view->release();
        bound.references-=2;
        rt::retireQueued(restored);
        call(2,65,handle,15,0);
        consume();
        if (!shadow.expired() || call(2,64,handle,15,out) || guest[out/4])
            throw std::runtime_error("Unbound texture retained storage");
    }
    std::puts("[Metal check] FIFO 2D and cube slots restored DXT, mip settings and identity after release");
    // Exercise the player path without constructing a compatibility texture.
    // The guest can retain a single face/mip beyond its last parent reference.
    for (bool cube:{false,true}) {
        const uint32_t imageArgs[]={handle,8,8,2,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,out,0};
        const uint32_t cubeArgs[]={handle,8,2,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,out,0};
        if (createGuestImage(device,cube ? cubeArgs : imageArgs,cube))
            throw std::runtime_error("Native image allocation failed");
        const auto parent=guest[out/4];
        auto& image=objects.at(parent);
        std::weak_ptr<void> owner=image.owner;
        const uint32_t face=cube ? 5 : 0;
        auto native=rt::textureImage(parent,image.descriptor);
        if (!native || native->levels!=2 || rt::textureImage(parent,image.descriptor+1) ||
            rt::textureExtent(parent,image.descriptor,0)!=((uint64_t(8)<<32)|8) ||
            rt::textureExtent(parent,image.descriptor,1)!=((uint64_t(4)<<32)|4) ||
            rt::textureExtent(parent,image.descriptor,2) || rt::textureExtent(parent,image.descriptor,UINT32_MAX))
            throw std::runtime_error("Invalid native texture level metadata");
        native.reset();
        const UploadMip mip{parent,face,1};
        const auto serial=nextObjectSerial;
        auto info=guestSurfaceInfo(0,mip);
        std::vector<uint8_t> pixels(4*4*4,0x71),readback(pixels.size());
        if (!fo2CanUploadMip(mip) || fo2CanUploadMip({parent,face,2}) ||
            fo2CanUploadMip({parent,face+1,1}) || info.width!=4 || info.height!=4 ||
            !transferPackedSurface(0,mip,info,pixels,true) ||
            !transferPackedSurface(0,mip,info,readback,false) || pixels!=readback ||
            image.children || serial!=nextObjectSerial)
            throw std::runtime_error("Direct texture upload lost face, level or pixels");
        const auto* asyncTex=std::getenv("NFSU2_ASYNC_TEX");
        if (!cube && (!asyncTex || *asyncTex!='0')) {
            const auto mapped=allocateGuest(8);
            if (!rt::beginMipWrite(parent,1,mapped,0,D3DLOCK_DISCARD) ||
                guest[mapped/4]!=16 || rt::beginMipWrite(parent,1,mapped,0,D3DLOCK_DISCARD))
                throw std::runtime_error("Invalid staged mip mapping");
            std::fill(pixels.begin(),pixels.end(),0x63);
            auto* span=pointer(guest[mapped/4+1]);
            std::memcpy(span,pixels.data(),pixels.size());
            if (!rt::endMipWrite(parent,1) || rt::endMipWrite(parent,1))
                throw std::runtime_error("Invalid mip commit");
            rt::reclaimMips();
            if (rt::pendingMipBytes!=pixels.size() || rt::queue[rt::tail.load()].p0!=span)
                throw std::runtime_error("Mip was copied or retired before consumption");
            consume();
            rt::reclaimMips();
            if (rt::pendingMipBytes || !rt::pendingMips.empty() ||
                !transferPackedSurface(0,mip,info,readback,false) || pixels!=readback)
                throw std::runtime_error("Pinned mip lifetime or pixels changed");
            if (!rt::beginMipWrite(parent,1,mapped,0,0) ||
                std::memcmp(pointer(guest[mapped/4+1]),pixels.data(),pixels.size()))
                throw std::runtime_error("Repeated write lost previous mip pixels");
            pixels[0]=0x27;
            *static_cast<uint8_t*>(pointer(guest[mapped/4+1]))=pixels[0];
            if (!rt::endMipWrite(parent,1)) throw std::runtime_error("Repeated mip commit failed");
            consume();
            rt::reclaimMips();
            if (!transferPackedSurface(0,mip,info,readback,false) || pixels!=readback)
                throw std::runtime_error("Repeated write changed untouched pixels");
            const auto region=allocateGuest(sizeof(RECT));
            auto& r=*static_cast<RECT*>(pointer(region));
            r={0,1,4,5};
            if (rt::beginMipWrite(parent,1,mapped,region,0))
                throw std::runtime_error("Out-of-range mip rows accepted");
            r={1,1,3,3};
            if (!rt::beginMipWrite(parent,1,mapped,region,0) ||
                guest[mapped/4]!=16 ||
                std::memcmp(pointer(guest[mapped/4+1]),pixels.data()+20,8) ||
                std::memcmp(pointer(guest[mapped/4+1]+16),pixels.data()+36,8))
                throw std::runtime_error("Partial mip read mismatch");
            std::memset(pointer(guest[mapped/4+1]),0x41,32);
            // The producer dirtied the padding too. Only the two inner
            // pixels of each selected row may change.
            std::fill(pixels.begin()+20,pixels.begin()+28,0x41);
            std::fill(pixels.begin()+36,pixels.begin()+44,0x41);
            if (!rt::endMipWrite(parent,1) || rt::pendingMipBytes!=32)
                throw std::runtime_error("Incorrect mip row transfer size");
            consume();
            rt::reclaimMips();
            if (!transferPackedSurface(0,mip,info,readback,false) || pixels!=readback)
                throw std::runtime_error("Partial mip upload changed untouched rows");
            std::puts("[Metal check] Pinned mip span, repeated and partial writes, FIFO retirement and readback passed");
        }
        const uint32_t args[]={parent,cube ? face : 1,cube ? 1 : out,out};
        auto query=[&] { return querySurfaceObject(cube ? 4 : 3,18,image,args); };
        if (image.native || !image.texture || owner.expired() || query() || fo2CanUploadMip(mip))
            throw std::runtime_error("Native image view creation failed");
        const auto child=guest[out/4];
        auto& view=objects.at(child);
        if (view.native || !view.owner || view.pixels.face!=face || view.pixels.level!=1 ||
            view.pixels.storage!=image.pixels.storage || query() || guest[out/4]!=child ||
            view.references!=2 || image.children!=1)
            throw std::runtime_error("Mip alias or parent reference mismatch");
        const auto mapped=allocateGuest(8);
        if (mapGuestPixels(parent,image.kind,face,1,mapped,nullptr,D3DLOCK_DISCARD))
            throw std::runtime_error("Native image mapping failed");
        write(guest[mapped/4+1],0xff336699);
        if (finishPixels(parent,face*32+1) || releaseGuest(parent) || owner.expired() ||
            lockSurface(child,mapped,nullptr,D3DLOCK_READONLY) ||
            guest[guest[mapped/4+1]/4]!=0xff336699 || finishPixels(child,0))
            throw std::runtime_error("Surface lost parent pixels after release");
        if (releaseGuest(child)!=1 || releaseGuest(child) || !owner.expired() ||
            objects.count(parent) || objects.count(child))
            throw std::runtime_error("Retired mip retained its image");
    }
    std::puts("[Metal check] Native 2D and cube mip aliases, readback and parent retirement passed");
    {
        SurfaceHandle *back=nullptr,*depth=nullptr,*face=nullptr,*temporary=nullptr;
        CubeHandle* cube=nullptr;
        if (FAILED(device->GetBackBuffer(0,0,D3DBACKBUFFER_TYPE_MONO,&back)) ||
            FAILED(device->GetDepthStencilSurface(&depth)) || !back || !depth ||
            FAILED(backendCreateCubeTexture(device,16,2,D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&cube)) ||
            FAILED(cube->GetCubeMapSurface(D3DCUBEMAP_FACE_NEGATIVE_Z,1,&face)) ||
            FAILED(device->CreateDepthStencilSurface(8,8,D3DFMT_D24S8,D3DMULTISAMPLE_NONE,0,0,&temporary,nullptr)))
            throw std::runtime_error("Target fixture creation failed");
        for (const bool isCube:{false,true}) {
            const auto texture=publishTexture(backendAllocateTexture(device,16,16,2,isCube ? 6 : 1,
                D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT));
            const auto serial=nextObjectSerial;
            const unsigned side=isCube ? 5 : 0;
            if (rt::bindMipTarget(texture,!isCube,0,0) || rt::bindMipTarget(texture,isCube,side+1,0) ||
                rt::bindMipTarget(texture,isCube,side,2) || !rt::bindMipTarget(texture,isCube,side,1) ||
                nextObjectSerial!=serial || objects.at(texture).children || !rt::viewportKnown ||
                rt::viewportShadow.Width!=8 || rt::viewportShadow.Height!=8)
                throw std::runtime_error("Invalid direct texture target or unexpected guest surface");
            std::weak_ptr<BackendSurface> view=rt::colorBinding.storage;
            releaseGuest(texture);
            rt::colorBinding={};
            consume();
            if (view.expired() || view.lock()->view->baseFace!=side || view.lock()->view->baseLevel!=1 ||
                backendAttachment(device,false)!=view.lock())
                throw std::runtime_error("Direct target lost its image or mip in flight");
            backendApplyState(rt::commandContext,{fo2render::StateField::ColorTarget,0,0,0,backendSurface(back)});
            rt::targetPins[rt::arenaIndex].clear();
            if (!view.expired()) throw std::runtime_error("Retired direct target remained pinned");
        }
        std::puts("[Metal check] Direct 2D and cube targets survived texture retirement without guest surfaces");
        auto colorHandle=wrap(face,Kind::Surface),depthHandle=wrap(temporary,Kind::Surface);
        auto* colorStorage=objects.at(colorHandle).surface;
        auto* depthStorage=objects.at(depthHandle).surface;
        std::weak_ptr<fo2render::Image> colorView=colorStorage->view,depthView=depthStorage->view;
        cube->release();
        // Drain explicitly so a synchronous read cannot hide stale producer state.
        const auto input=allocateGuest(sizeof(D3DVIEWPORT9));
        const auto output=allocateGuest(sizeof(D3DVIEWPORT9));
        const D3DVIEWPORT9 a{1,2,4,3,.1f,.8f},b{2,1,3,5,.2f,.9f},full{0,0,8,8,0,1};
        auto verify=[&](const D3DVIEWPORT9& expected) {
            consume();
            D3DVIEWPORT9 live{};
            if (!rt::viewportKnown || call(2,48,handle,output) ||
                !backendReadState(rt::commandContext,{fo2render::StateField::Viewport},&live) ||
                std::memcmp(&live,&expected,sizeof live) || std::memcmp(pointer(output),&live,sizeof live))
                throw std::runtime_error("Viewport mirror differs from active state");
        };
        for (bool direct:{false,true}) {
            auto send=[&](uint32_t method,uint32_t self,uint32_t x=0,uint32_t y=0) {
                uint32_t args[]={self,x,y};
                if (direct) {
                    rt::enabled=true;
                    const bool queued=(method==37 || method==47) ? fo2QueueState(method,args)
                                                                : fo2QueueBlock(method,args);
                    rt::enabled=false;
                    if (queued) return;
                    if (!rt::recordingBlock || (method!=37 && method!=47))
                        throw std::runtime_error("Unexpected direct viewport dispatch refusal");
                }
                if (call(method<=5 ? 11 : 2,method,self,x,y))
                    throw std::runtime_error("Deferred viewport dispatch failed");
            };
            auto set=[&](const D3DVIEWPORT9& v) {
                std::memcpy(pointer(input),&v,sizeof v);
                send(47,handle,input);
                std::memset(pointer(input),0,sizeof v);
            };
            for (unsigned scope:{0u,D3DSBT_PIXELSTATE,D3DSBT_VERTEXSTATE,D3DSBT_ALL}) {
                set(a);
                verify(a);
                if (!scope) {
                    send(60,handle);
                    set(b);
                    verify(a);
                    send(37,handle,0,colorHandle);
                    verify(full);
                    send(61,handle,out);
                } else send(59,handle,scope,out);
                const auto block=guest[out/4];
                send(37,handle,0,colorHandle);
                verify(full);
                send(5,block);
                verify(!scope ? b : scope==D3DSBT_PIXELSTATE ? full : a);
                set(b);
                send(4,block);
                set(a);
                verify(a);
                send(5,block);
                call(11,2,block);
                verify(scope==D3DSBT_PIXELSTATE ? a : b);
                if (rt::blockViewports.count(block)) throw std::runtime_error("Viewport block survived retirement");
            }
        }
        std::puts("[Metal check] Direct and deferred viewport recording, target reset, capture and apply passed");
        call(2,37,handle,0,colorHandle);
        call(2,39,handle,depthHandle);
        if (!rt::viewportKnown || rt::viewportShadow.Width!=8 || rt::viewportShadow.Height!=8 ||
            !rt::colorBinding.known || !rt::depthBinding.known)
            throw std::runtime_error("Queued target viewport mismatch");
        for (auto h:{colorHandle,depthHandle}) {
            --objects.at(h).references;
            rt::retireQueued(h);
        }
        consume();
        const auto published=nextObjectSerial;
        rt::resetBindings();
        if (!rt::saveTargets() || rt::savedTargets.color.get()!=colorStorage ||
            rt::savedTargets.depth.get()!=depthStorage || nextObjectSerial!=published)
            throw std::runtime_error("Initial attachment snapshot created handles or lost targets");
        call(2,39,handle,0);
        if (rt::restoreTargets()!=2 || rt::restoreTargets()!=0)
            throw std::runtime_error("Native attachments were not consumed once");
        call(2,39,handle,0);
        if (!rt::saveTargets() || rt::restoreTargets()!=1 || rt::depthBinding.storage ||
            nextObjectSerial!=published)
            throw std::runtime_error("Null depth was lost or a target handle was published");
        consume();
        // Both views are still pinned by the first pair.
        rt::depthBinding={backendRetain(depthStorage),true};
        backendApplyState(rt::commandContext,{fo2render::StateField::DepthTarget,0,0,0,depthStorage});
        rt::targetPins[rt::arenaIndex].clear();
        if (rt::asyncTargetsOn()) {
            for (const bool isDepth:{false,true}) {
                const auto status=isDepth ? call(2,40,handle,out) : call(2,38,handle,0,out);
                const auto h=guest[out/4];
                if (status || !h || objects.at(h).native || objects.at(h).surface!=(isDepth ? depthStorage : colorStorage) ||
                    objects.at(h).references!=1)
                    throw std::runtime_error("Native target query lost storage or retained a guest reference");
                releaseGuest(h);
            }
        }
        SurfaceHandle *colorRead=nullptr,*depthRead=nullptr,*alias=nullptr;
        D3DVIEWPORT9 vp{};
        if (FAILED(device->GetRenderTarget(0,&colorRead)) || FAILED(device->GetDepthStencilSurface(&depthRead)) ||
            !backendReadState(rt::commandContext,{fo2render::StateField::Viewport},&vp) || vp.Width!=8 || vp.Height!=8 ||
            backendSurface(colorRead)!=colorStorage || backendSurface(depthRead)!=depthStorage ||
            colorStorage->view->baseFace!=5 || colorStorage->view->baseLevel!=1 ||
            !depthStorage->view->depth || !depthStorage->view->stencil)
            throw std::runtime_error("Target storage lost after queued release");
        auto* parent=colorRead->acquireParent();
        if (!parent || parent->GetType()!=D3DRTYPE_CUBETEXTURE)
            throw std::runtime_error("Restored cube surface lost container");
        auto* restoredCube=static_cast<CubeHandle*>(parent);
        if (FAILED(restoredCube->GetCubeMapSurface(D3DCUBEMAP_FACE_NEGATIVE_Z,1,&alias)) || alias!=colorRead)
            throw std::runtime_error("Restored cube surface lost identity");
        alias->release();
        restoredCube->release();
        colorRead->release();
        depthRead->release();
        backendApplyState(rt::commandContext,{fo2render::StateField::ColorTarget,0,0,0,backendSurface(back)});
        backendApplyState(rt::commandContext,{fo2render::StateField::DepthTarget,0,0,0,backendSurface(depth)});
        back->release();
        depth->release();
        rt::resetBindings();
        rt::viewportKnown=false;
        if (!colorView.expired() || !depthView.expired())
            throw std::runtime_error("Unbound target views retained");
        std::puts("[Metal check] FIFO cube mip and depth/stencil survived release and restored their views");
    }
    {
        SurfaceHandle *source=nullptr,*mip=nullptr,*copyMip=nullptr,*target=nullptr,*stage=nullptr;
        ImageHandle *texture=nullptr,*copy=nullptr;
        constexpr auto format=D3DFMT_A8R8G8B8;
        if (FAILED(device->CreateOffscreenPlainSurface(6,4,format,D3DPOOL_SYSTEMMEM,&source,nullptr)) ||
            FAILED(backendCreateTexture(device,16,16,2,0,format,D3DPOOL_MANAGED,&texture)) ||
            FAILED(backendCreateTexture(device,16,16,2,0,format,D3DPOOL_MANAGED,&copy)) ||
            FAILED(texture->GetSurfaceLevel(1,&mip)) || FAILED(copy->GetSurfaceLevel(1,&copyMip)) ||
            FAILED(device->CreateRenderTarget(8,8,format,D3DMULTISAMPLE_NONE,0,0,&target,nullptr)) ||
            FAILED(device->CreateOffscreenPlainSurface(8,8,format,D3DPOOL_SYSTEMMEM,&stage,nullptr)))
            throw std::runtime_error("Transfer fixture creation failed");
        D3DLOCKED_RECT lock{};
        if (FAILED(source->LockRect(&lock,nullptr,0))) throw std::runtime_error("Transfer fixture lock failed");
        for (int y=0;y<4;y++) for (int x=0;x<6;x++) {
            const uint32_t color=0xff112200u+uint32_t(y*6+x);
            std::memcpy(static_cast<uint8_t*>(lock.pBits)+y*lock.Pitch+x*4,&color,4);
        }
        source->UnlockRect();
        const auto src=wrap(source,Kind::Surface),dst=wrap(mip,Kind::Surface);
        const auto first=wrapTexture(texture),second=wrapTexture(copy),sample=wrap(copyMip,Kind::Surface);
        const auto rtHandle=wrap(target,Kind::Surface),read=wrap(stage,Kind::Surface);
        auto put=[](const auto& value) {
            auto h=allocateGuest(sizeof value);
            std::memcpy(pointer(h),&value,sizeof value);
            return h;
        };
        const auto rect=put(RECT{2,1,4,3}),point=put(POINT{3,4});
        const auto crop=put(RECT{3,4,5,6}),region=put(RECT{2,2,6,6});
        uint32_t upload[]={handle,src,rect,dst,point};
        uint32_t blit[]={handle,sample,crop,rtHandle,region,D3DTEXF_POINT},download[]={handle,rtHandle,read};
        if (!rt::queueSurfaceTransfer(30,upload,&words,&status) || words!=5 || status ||
            rt::copyTexture(src,second) || !rt::copyTexture(first,second) ||
            !rt::queueSurfaceTransfer(34,blit,&words,&status) || words!=6 || status ||
            !rt::queueSurfaceTransfer(32,download,&words,&status) || words!=3 || status)
            throw std::runtime_error("Transfer queue rejected valid regions");
        for (auto h:{rect,crop,region}) std::memset(pointer(h),0,sizeof(RECT));
        std::memset(pointer(point),0,sizeof(POINT));
        for (auto h:{src,dst,first,second,sample,rtHandle}) {
            --objects.at(h).references;
            rt::retireQueued(h);
        }
        consume();
        if (FAILED(stage->LockRect(&lock,nullptr,D3DLOCK_READONLY)))
            throw std::runtime_error("Transfer fixture read failed");
        for (int y=0;y<8;y++) for (int x=0;x<8;x++) {
            uint32_t actual;
            std::memcpy(&actual,static_cast<uint8_t*>(lock.pBits)+y*lock.Pitch+x*4,4);
            const uint32_t expected=x>=2 && x<6 && y>=2 && y<6 ?
                0xff112200u+uint32_t((1+(y-2)/2)*6+2+(x-2)/2) : 0;
            if (actual!=expected) throw std::runtime_error("Queued mip upload/copy/blit/readback pixel mismatch");
        }
        stage->UnlockRect();
        --objects.at(read).references;
        rt::retireQueued(read);
        consume();
        std::puts("[Metal check] FIFO partial mip upload, texture copy, scaled blit and 64 readback pixels passed");
    }
    {
        D3DMATRIX transform{},scale{};
        for (int i=0;i<4;i++) transform.m[i][i]=scale.m[i][i]=1;
        transform.m[3][0]=3;
        scale.m[0][0]=2;
        D3DMATERIAL9 material{};
        material.Diffuse.g=0.25f;
        material.Specular.r=0.75f;
        material.Power=11;
        const auto input=allocateGuest(sizeof material);
        std::memcpy(pointer(input),&transform,sizeof transform);
        call(2,44,handle,D3DTS_WORLD,input);
        std::memcpy(pointer(input),&scale,sizeof scale);
        call(2,46,handle,D3DTS_WORLD,input);
        std::memcpy(pointer(input),&material,sizeof material);
        call(2,49,handle,input);
        const D3DRECT rects[]={{-2,1,3,4},{13,14,20,20}};
        std::memcpy(pointer(input),rects,sizeof rects);
        if (!rt::queueClear(rt::commandContext,{0,D3DCLEAR_TARGET,0xff000000,1,0},0,false) ||
            !rt::queueClear(rt::commandContext,{2,D3DCLEAR_TARGET,0xffff0000,1,0},input,false))
            throw std::runtime_error("Partial clear submission failed");
        std::memset(pointer(input),0,sizeof material);
        consume();
        transform.m[0][0]=2;
        transform.m[3][0]=6;
        if (call(2,45,handle,D3DTS_WORLD,input) || std::memcmp(pointer(input),&transform,sizeof transform) ||
            call(2,50,handle,input) || std::memcmp(pointer(input),&material,sizeof material))
            throw std::runtime_error("Queued transform or material round trip failed");
        SurfaceHandle *source=nullptr,*stage=nullptr;
        if (FAILED(device->GetRenderTarget(0,&source)) ||
            FAILED(device->CreateOffscreenPlainSurface(16,16,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&stage,nullptr)) ||
            FAILED(device->GetRenderTargetData(source,stage)))
            throw std::runtime_error("Clear fixture readback failed");
        D3DLOCKED_RECT lock{};
        if (FAILED(stage->LockRect(&lock,nullptr,D3DLOCK_READONLY)))
            throw std::runtime_error("Clear fixture lock failed");
        for (int y=0;y<16;y++) for (int x=0;x<16;x++) {
            uint32_t actual;
            std::memcpy(&actual,static_cast<uint8_t*>(lock.pBits)+y*lock.Pitch+x*4,4);
            const bool red=(x<3 && y>=1 && y<4) || (x>=13 && y>=14);
            if (actual!=(red ? 0xffff0000u : 0xff000000u))
                throw std::runtime_error("Queued clipped clear mismatch");
        }
        stage->UnlockRect();
        std::vector<uint8_t> bmp;
        const fo2guest::BitmapRect crop{1,1,4,5};
        if (FAILED(encodeGameBitmap(backendSurface(stage),&crop,bmp)) || bmp.size()!=54+4*3*4 ||
            bmp[56]!=0 || bmp[54+3*12+2]!=255 || bmp[54+3*12+10]!=0)
            throw std::runtime_error("Cropped guest screenshot mismatch");
        if (FAILED(captureGameFrame(device,backendSurface(stage))) || FAILED(encodeGameBitmap(backendSurface(stage),nullptr,bmp)) ||
            bmp.size()!=54+16*16*4)
            throw std::runtime_error("Full guest screenshot readback failed");
        std::puts("[Metal check] Native full and cropped guest BMP readback passed");
        stage->release();
        source->release();
        std::puts("[Metal check] Native transforms, material and two clipped clears passed (256 pixels)");
    }
    backendApplyState(rt::commandContext,{fo2render::StateField::Raster,0,D3DRS_CULLMODE,previous});
    --objects.at(handle).references;
    retireGuestObject(handle,[](GraphicsObject* p,auto){if (p) p->release();});
    delete[] rt::queue;rt::queue=nullptr;rt::head=0;rt::tail=0;
    rt::resetBindings();
    rt::commandContext=nullptr;rt::deviceNative=nullptr;rt::deviceHandle=rt::deviceDescriptor=rt::deviceSerial=0;rt::forgetShadow();
    guestBase=nullptr;allocateGuest=nullptr;freeGuest=nullptr;
    std::puts("[Metal check] FIFO state recording, live reads, snapshot and early retirement passed");
}
// Exercise ordered parent and child retirement without creating a device.
// The mock models a surface owned by a binding and by its texture container.
bool fo2MatchesDescriptor(uint32_t handle,uint32_t descriptor);
extern "C" unsigned fo2_submit_state(uint32_t,uint32_t,uint32_t,uint32_t,const uint32_t*);
int fo2CheckMetalBridgeResetCPU(){
    if(!objects.empty()||rt::running.load())
        throw std::runtime_error("Reset bridge CPU test requires an idle bridge");
    struct CounterObject : GraphicsObject {
        std::atomic<ULONG> refs{1};std::atomic<unsigned>& destroyed;GraphicsObject* parent;
        CounterObject(std::atomic<unsigned>& d,GraphicsObject* p=nullptr):destroyed(d),parent(p){if(parent)parent->retain();}
        ULONG retain() override {return ++refs;}
        ULONG release() override {auto n=--refs;if(!n){if(parent)parent->release();++destroyed;delete this;}return n;}
    };
    static std::vector<uint8_t> guest(8192);static uint32_t next=16;
    static std::vector<uint32_t> freed;
    next=16;freed.clear();
    auto savedBase=guestBase;auto savedAllocate=allocateGuest;auto savedFree=freeGuest;
    auto savedQueue=rt::queue;const auto savedHead=rt::head.load(),savedTail=rt::tail.load();
    guestBase=guest.data();
    allocateGuest=[](uint32_t bytes){uint32_t out=next;next+=(bytes+15)&~15u;
        if(next>guest.size())throw std::runtime_error("Reset CPU guest allocator exceeded");return out;};
    freeGuest=[](uint32_t address){freed.push_back(address);};
    rt::queue=new rt::Cmd[rt::queueSize];rt::head=0;rt::tail=0;
    std::atomic<unsigned> destroyed{0},retired{0};
    auto* parent=new CounterObject(destroyed);
    auto* surface=new CounterObject(destroyed,parent);
    const uint32_t parentHandle=wrap(parent,Kind::Texture),surfaceHandle=wrap(surface,Kind::Surface);
    attachTextureSurface(parentHandle,surfaceHandle);
    const auto savedEnabled=rt::enabled;
    surface->retain(); // the render target binding; Reset drops it after queued holds
    bool binding=true;
    auto cleanup=[&]{
        // Only this test's objects exist; do not dereference retired native pointers.
        if(!destroyed.load()){while(rt::tail.load()!=rt::head.load()){
            auto i=rt::tail.load();rt::exec(rt::queue[i&(rt::queueSize-1)]);rt::tail=i+1;}}
        if(binding){binding=false;surface->release();}
        objects.clear();addresses.clear();handlesRetiredEpoch.fetch_add(1,std::memory_order_release);
        rt::enabled=savedEnabled;
        delete[] rt::queue;rt::queue=savedQueue;
        rt::head=savedHead;rt::tail=savedTail;guestBase=savedBase;allocateGuest=savedAllocate;freeGuest=savedFree;
    };
    try{
        parent->retain(); // simulate a second owned result from Get*
        rt::enabled=true;
        auto checkRefs=[&](uint32_t h) {
            uint32_t table=0;
            std::memcpy(&table,pointer(h),4);
            const uint64_t high=uint64_t(table)<<32;
            const auto before=rt::head.load();
            if (!table || fo2ResourceRef(h,false)!=(high|2) || fo2ResourceRef(h,true)!=(high|1) ||
                objects.at(h).references!=1 || rt::head.load()!=before)
                throw std::runtime_error("Direct guest references changed ownership or FIFO");
        };
        checkRefs(parentHandle);
        if (rt::asyncBuffersOn()) {
            for (auto kind:{Kind::Surface,Kind::Texture,Kind::Cube,Kind::VertexBuffer,Kind::IndexBuffer,
                            Kind::StateBlock,Kind::Declaration,Kind::VertexShader,Kind::PixelShader,Kind::D3D9}) {
                const auto before=retired.load();
                auto* temporary=new CounterObject(retired);
                const auto h=wrap(temporary,kind);
                const auto table=objects.at(h).descriptor;
                if (fo2ResourceRef(h,true)!=(uint64_t(table)<<32) || rt::cachedObject(h) ||
                    retired.load()!=before || rt::head.load()!=1)
                    throw std::runtime_error("Resource retirement did not preserve the queued owner");
                rt::exec(rt::queue[0]);rt::head=0;rt::tail=0;freed.clear();
                if (retired.load()!=before+1) throw std::runtime_error("Resource not released exactly once");
            }
        }
        if (uint32_t(fo2ResourceRef(surfaceHandle,false))!=2 ||
            uint32_t(fo2ResourceRef(surfaceHandle,true))!=1 ||
            objects.at(surfaceHandle).references!=1 || fo2ResourceRef(0,false))
            throw std::runtime_error("Surface reference count or invalid handle check failed");
        uint32_t count=0;
        if(wrap(parent,Kind::Texture)!=parentHandle || parent->refs!=2 ||
           !nfsD3dReferenceShortcut(3,2,&parentHandle,&count) || count!=1 ||
           !nfsD3dReferenceShortcut(3,1,&parentHandle,&count) || count!=2 ||
           !nfsD3dReferenceShortcut(3,2,&parentHandle,&count) || count!=1 ||
           parent->refs!=2 || rt::head.load())
            throw std::runtime_error("Guest references leaked into native ownership");
        rt::enabled=savedEnabled;
        if(releaseGuest(parentHandle)!=0 || releaseGuest(parentHandle)!=0 ||
           rt::head.load() || !objects.count(parentHandle) || parent->refs!=2)
            throw std::runtime_error("Live child lost its parent handle");
        if (createGeometryHandle(true,16,0,0) || createGeometryHandle(false,0,0,0))
            throw std::runtime_error("Invalid geometry descriptor accepted");
        if (rt::asyncBuffersOn()) {
            const auto out=allocateGuest(4);
            uint32_t args[7]={0,16,D3DUSAGE_DYNAMIC,D3DFMT_INDEX32,D3DPOOL_DEFAULT,out,0};
            uint32_t words=0,status=0;
            if (!rt::createBufferAsync(nullptr,27,args,&words,&status) || words!=7 || status)
                throw std::runtime_error("Native index buffer creation failed");
            const auto handle=*static_cast<uint32_t*>(pointer(out));
            const auto& object=objects.at(handle);
            std::weak_ptr<void> lifetime=object.owner;
            if (object.native || !object.geometry || object.geometry->indexBytes!=4 ||
                rt::bufferShadows.at(handle).guest)
                throw std::runtime_error("Premature dynamic buffer mirror");
            const uint32_t src=0x12345678;
            rt::enabled=true;
            if (!fo2UploadGroupGeometry(handle,4,&src,4,false) || rt::bufferShadows.at(handle).guest)
                throw std::runtime_error("Direct update allocated a guest mirror");
            while (rt::tail.load()!=rt::head.load()) {
                auto i=rt::tail.load();rt::exec(rt::queue[i&(rt::queueSize-1)]);rt::tail=i+1;
            }
            // No worker runs in this test. Read the ordered revision inline.
            rt::enabled=false;
            uint32_t lockArgs[]={handle,4,4,out,D3DLOCK_READONLY};
            if (!rt::lockBufferAsync(7,lockArgs,&words,&status) || status ||
                std::memcmp(pointer(*static_cast<uint32_t*>(pointer(out))),&src,4) ||
                !rt::unlockBufferAsync(7,lockArgs,&words,&status) || status)
                throw std::runtime_error("First read missed the native buffer update");
            releaseGuest(handle);
            if (!lifetime.expired() || rt::bufferShadows.count(handle))
                throw std::runtime_error("Dynamic buffer retained after final release");
            freeGuest(out);
            rt::enabled=savedEnabled;
        }
        // The guest may overwrite the source and retire a handle before
        // rendering begins. Only the FIFO owns the wrapper at that point.
        for (bool index:{false,true}) {
            auto handle=createGeometryHandle(index,16,D3DUSAGE_DYNAMIC,index ? D3DFMT_INDEX16 : 0);
            auto& o=objects.at(handle);
            if(o.native || !o.geometry || o.geometry->indexBytes!=(index ? 2u : 0u))
                throw std::runtime_error("Missing native geometry binding");
            std::weak_ptr<void> lifetime=o.owner;
            auto storage=o.geometry->data;
            uint8_t bytes[]={1,2,3,4};
            rt::enabled=true;
            auto& mirror=rt::bufferShadows[handle];
            if (index) {
                mirror.guest=allocateGuest(16);
                mirror.dynamic=true;
                std::memset(pointer(mirror.guest),0xff,16);
                mirror.written.include(0,16);
            }
            if (fo2UploadGroupGeometry(handle,13,bytes,4,false) ||
                !fo2UploadGroupGeometry(handle,4,bytes,4,true))
                throw std::runtime_error("Invalid geometry write bounds");
            bytes[0]=9;
            const uint8_t expected[16]={0,0,0,0,1,2,3,4,9,2,3,4};
            if (!fo2UploadGroupGeometry(handle,8,bytes,4,false) ||
                (index ? std::memcmp(pointer(mirror.guest),expected,sizeof expected)!=0 : mirror.guest!=0))
                throw std::runtime_error("Incorrect geometry mirror after producer write");
            checkRefs(handle);
            --o.references;
            rt::retireQueued(handle);
            if (lifetime.expired() || fo2ResourceRef(handle,false))
                throw std::runtime_error("Invalid queued geometry lifetime");
            rt::enabled=savedEnabled;
            while(rt::tail.load()!=rt::head.load()){
                auto i=rt::tail.load();rt::exec(rt::queue[i&(rt::queueSize-1)]);rt::tail=i+1;
            }
            if(!lifetime.expired() || storage->version!=3 || storage->bytes[4]!=1 || storage->bytes[8]!=9 ||
               storage->bytes[3] || storage->bytes[12] || storage.use_count()!=1)
                throw std::runtime_error("Queued geometry lost data or retained a retired handle");
        }
        rt::head=0;rt::tail=0;freed.clear();
        std::puts("[Metal check] CPU geometry: direct references and queued copies survive guest retirement");
        // Force a global 20-bit wrap and reuse the exact same guest address.
        // Prime the lookup cache before retirement and reject the stale pair.
        const auto block=wrap(new CounterObject(retired),Kind::StateBlock);
        const auto serial=objects.at(block).serial;
        const auto token=objects.at(block).descriptor;
        if (!fo2MatchesDescriptor(block,token)) throw std::runtime_error("Missing block token");
        releaseGuest(block);
        if (fo2MatchesDescriptor(block,token)) throw std::runtime_error("Cached retired block");
        next=block;
        const auto resume=nextObjectSerial;
        nextObjectSerial=serial+(1u<<20);
        const auto recycled=wrap(new CounterObject(retired),Kind::StateBlock);
        nextObjectSerial=resume;
        const auto replacement=objects.at(recycled).descriptor;
        if (recycled!=block || fo2MatchesDescriptor(block,token) ||
            !fo2MatchesDescriptor(block,replacement) || rt::cachedObject(block)->serial==serial)
            throw std::runtime_error("Old descriptor reached recycled state block");
        const auto before=rt::head.load();
        try {
            fo2_submit_state(token,5,1,0,&block);
            throw std::runtime_error("Stale state call allowed indirect dispatch");
        } catch (const std::runtime_error& error) {
            if (std::strcmp(error.what(),"Stale graphics descriptor")) throw;
        }
        if (rt::head.load()!=before || objects.at(block).references!=1)
            throw std::runtime_error("Stale call mutated recycled block");
        releaseGuest(recycled);
        // Exercise every generation through publication and retirement,
        // keeping the allocator fixed on this slot until its last use.
        std::vector<bool> seen(descriptorLimit);
        seen[token & (descriptorLimit-1)]=seen[replacement & (descriptorLimit-1)]=true;
        for (uint32_t i=2;i<descriptorLimit;++i) {
            next=block;
            const auto h=wrap(new CounterObject(retired),Kind::StateBlock);
            const auto current=objects.at(h).descriptor;
            const auto generation=current & (descriptorLimit-1);
            if (h!=block || fo2_descriptor_kind(current)!=11 || seen[generation] ||
                !fo2MatchesDescriptor(block,current))
                throw std::runtime_error("Repeated or invalid graphics descriptor");
            seen[generation]=true;
            freed.clear();
            releaseGuest(h);
            if (i+1<descriptorLimit) {
                if (freed.size()!=1 || freed.front()!=h)
                    throw std::runtime_error("Graphics address retired early");
            } else if (!freed.empty() || fo2MatchesDescriptor(h,current) ||
                       *static_cast<const uint32_t*>(pointer(h)))
                throw std::runtime_error("Exhausted graphics address was recycled");
        }
        std::puts("[Metal check] CPU descriptors: 1048576 distinct generations, stale call rejected and slot retired");
        // Same guest handle AND same native address can denote a new object.
        // A video-sized shadow must not survive into a reused small cube face.
        rt::SurfaceShadow stale;
        stale.locked=true;stale.guest=allocateGuest(64);stale.native=surface;stale.serial=objects.at(surfaceHandle).serial;
        rt::surfaceShadows.emplace(surfaceHandle,stale);
        rt::sweepSurfaceShadows();
        if(rt::surfaceShadows.size()!=1)throw std::runtime_error("Live surface shadow was discarded");
        objects.at(surfaceHandle).serial+=uint64_t(1)<<32;
        rt::sweepSurfaceShadows();
        if(!rt::surfaceShadows.empty()||freed.size()!=1||freed.back()!=stale.guest)
            throw std::runtime_error("Reused surface address retained stale upload layout");
        freed.clear();
        std::puts("[Metal check] CPU surfaces: same guest/native address with new serial discards stale pixel shadow");
        --objects.at(surfaceHandle).references;
        if(!rt::cachedObject(surfaceHandle))throw std::runtime_error("Reset CPU surface lookup failed");
        rt::retireQueued(surfaceHandle);
        if(!objects.empty()||!addresses.empty()||
           freed.size()!=2||rt::cachedObject(surfaceHandle)||rt::head.load()!=2 || rt::queue[0].obj!=surface || rt::queue[1].obj!=parent)
            throw std::runtime_error("Reset retained a zero-reference surface/parent wrapper");
        rt::exec(rt::queue[0]);rt::tail=1;
        rt::exec(rt::queue[1]);rt::tail=2;
        if(destroyed.load())throw std::runtime_error("Queued release destroyed a still-bound surface");
        freed.clear();
        resetDescriptors();
        if (freed.size()!=1 || freed.front()!=block || !descriptorUses.empty())
            throw std::runtime_error("Guest teardown retained exhausted descriptor");
        binding=false;surface->release();
        if(destroyed.load()!=2)throw std::runtime_error("Reset binding/parent ownership did not retire cleanly");
        cleanup();
        std::puts("[Metal check] CPU reset: surfaces/parents retired, cached handles invalidated, binding ownership preserved");
        return 0;
    }catch(...){cleanup();throw;}
}
#endif


bool tryQueueGuestGraphics(uint32_t token,const uint32_t* args,uint32_t* argumentCount,uint32_t* result){
#if defined(NFS_R36S)
    if(!rt::enabled)return false;
    uint32_t kind=(token-methodBase)/4096,method=((token-methodBase)%4096)/16;
    return rt::tryDefer(kind,method,args,argumentCount,result);
#else
    (void)token;(void)args;(void)argumentCount;(void)result;return false;
#endif
}

#if defined(FO2_METAL) && defined(NFS_R36S)
static bool sceneDeviceCurrent(uint32_t handle,bool allowRecording=false) {
    if (!rt::enabled || !rt::deviceNative || handle!=rt::deviceHandle || !rt::shadow ||
        (!allowRecording && rt::recordingBlock) || fo2scene::unavailable.load()) return false;
    if (rt::deviceHandleEpoch==handlesRetiredEpoch.load(std::memory_order_acquire)) return true;
    auto device=rt::cachedObject(handle);
    return device && device->kind==Kind::Device && device->native==rt::deviceNative && device->serial==rt::deviceSerial;
}

bool fo2GroupBindings(uint32_t device,uint32_t declaration,uint32_t mask,const uint32_t* textures,
                      const float*& clipW) {
    if (!rt::deviceDescriptor || !sceneDeviceCurrent(device)) return false;
    using F=fo2render::StateField;
    fo2render::StateUpdate decl{F::Declaration};
    if (!rt::resolveBinding(decl,declaration)) return false;
    for (unsigned i=0;i<4;++i) {
        fo2render::StateUpdate texture{F::Texture,i};
        if ((mask&(1u<<i)) && !rt::resolveBinding(texture,textures[i])) return false;
    }
    clipW=rt::shadow->vscValid[3] ? rt::shadow->vsc[3] : nullptr;
    return true;
}

extern "C" int fo2_bind_mip_target(uint32_t device,uint32_t texture,uint32_t cube,uint32_t face) {
    return rt::asyncTargetsOn() && sceneDeviceCurrent(device) && rt::bindMipTarget(texture,cube,face,0);
}

// Only the two lifted functions owning 0x8da7cc and 0x8da7d0 use this slot.
extern "C" int fo2_save_targets(uint32_t device) {
    return rt::asyncTargetsOn() && sceneDeviceCurrent(device) && rt::saveTargets();
}
extern "C" int fo2_restore_targets() {
    return rt::restoreTargets();
}

// PackedGroup already knows the field and has validated the source range.
// Preserve the same producer mirrors as subsequent ungrouped commands.
bool fo2GroupState(uint32_t device,fo2render::StateUpdate u,uint32_t handle) {
    if (!sceneDeviceCurrent(device)) return false;
    using F=fo2render::StateField;
    switch (u.field) {
    case F::VertexFloat:
        return rt::queueParameters(true,u.slot,u.value,u.data,rt::commandContext);
    case F::Declaration: case F::Sampler: case F::Raster:
        return rt::submitBinding(u,handle,rt::commandContext,true);
    default: return false;
    }
}

bool fo2BeginGroupPacket(uint32_t device) {
    if (!rt::compactMaterials || !sceneDeviceCurrent(device) || !rt::commandContext) return false;
    rt::beginGroup(rt::commandContext);
    return true;
}
void fo2GroupTraversal(fo2scene::MaterialTraversal traversal,uint32_t count) {
    if (!rt::groupContext) return;
    // Publish the reverse draws and their final restore before accumulating
    // the forward depth/material overrides. This is not a worker wait.
    rt::groupBarrier();
    rt::groupTraversal=traversal;
    if (rt::auditPasses) {
        if (traversal==fo2scene::MaterialTraversal::Reverse) rt::passAudit.reverse+=count;
        else rt::passAudit.forward+=count;
    }
}
void fo2EndGroupPacket() {
    rt::endGroup();
}

// BeginScene and EndScene already succeed without queueing anything in
// queueDeviceCall. Metal pass boundaries follow render targets and clears.
// Preserve the lifted table register and leave capture paths untouched.
uint32_t fo2SceneBoundary(uint32_t device) {
    return sceneDeviceCurrent(device) ? rt::deviceDescriptor : 0;
}

uint32_t fo2ClearFrame(uint32_t device,uint32_t flags,uint32_t color,uint32_t depthBits) {
    if (!rt::deviceDescriptor || !sceneDeviceCurrent(device)) return 0;
    fo2render::ClearRegion region{0,flags,color,0,0};
    std::memcpy(&region.depth,&depthBits,sizeof region.depth);
    return rt::queueClear(rt::commandContext,region,0,true) ? rt::deviceDescriptor : 0;
}

uint32_t fo2PresentFrame(uint32_t device,void (*begin)()) {
    if (!rt::deviceDescriptor || !sceneDeviceCurrent(device) ||
        deviceResetPending || !hostWindow.load()) return 0;
    const auto table=rt::deviceDescriptor;
    begin();
    rt::queuePresent(true);
    return table;
}

// Cold operations whose result is needed before the lifted caller resumes.
// Never hold objectsMutex while waiting for earlier FIFO work to finish.
template<class Work> static uint32_t orderedResource(Work work) {
    uint32_t status=0;
    rt::runOnRenderThread([&]{
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        status=work();
    });
    return status;
}

static fo2render::PixelTarget uploadTarget(const Object& object,UploadMip mip) {
    if (!mip.texture) return object.kind==Kind::Surface ? object.pixels : fo2render::PixelTarget{};
    if (!object.texture) return {};
    return {object.pixels.storage,mip.face,mip.level};
}

bool fo2CanUploadMip(UploadMip mip) {
    auto* entry=rt::cachedObject(mip.texture);
    if (!entry || !entry->texture || entry->children || mip.face>=6 || mip.level>=32 ||
        rt::texLocks.count(lockKey(mip.texture,mip.level))) return false;
    auto image=backendImage(entry->texture);
    if (!image || mip.face>=image->faces || mip.level>=image->levels || image->depth) return false;
    return true;
}

fo2guest::SurfaceInfo guestSurfaceInfo(uint32_t handle,UploadMip mip) {
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    if (mip.texture) handle=mip.texture;
    auto it=objects.find(handle);
    if (it==objects.end()) return {};
    D3DSURFACE_DESC desc{};
    auto target=uploadTarget(it->second,mip);
    if (!target.storage || FAILED(backendDescribe(target,&desc))) return {};
    describeOriginal(handle,&desc);
    return {desc.Width,desc.Height,uint32_t(desc.Format)};
}

static bool prepareSurfaceWrite(uint32_t handle) {
    auto shadow=rt::surfaceShadows.find(handle);
    if (shadow!=rt::surfaceShadows.end()) {
        if (shadow->second.locked) return false;
        rt::dropSurfaceShadows(shadow->second.parent);
    }
    return true;
}

#ifdef __APPLE__
bool uploadStartupBlocks(uint32_t surface,UploadMip mip,uint32_t format,const std::vector<uint8_t>& bytes) {
    const auto handle=mip.texture ? mip.texture : surface;
    if (mip.face || mip.level || (!mip.texture && !prepareSurfaceWrite(surface))) return false;
    return orderedResource([&]() -> uint32_t {
        auto it=objects.find(handle);
        if (it==objects.end() || resourceLocks.count(lockKey(handle,0))) return 0;
        const auto& entry=it->second;
        if (mip.texture ? entry.kind!=Kind::Texture : entry.kind!=Kind::Surface || !entry.parent) return 0;
        const auto& view=entry.compressed;
        auto& texture=view.texture;
        if (!texture || texture->format!=format || view.face || view.level || texture->faces!=1 ||
            texture->width!=texture->height || (texture->width!=1024 && texture->width!=2048)) return 0;
        auto& raw=texture->bytes(0,0);
        if (bytes.size()!=raw.size()) return 0;
        // The texture stores RGBA for rendering and the original blocks for
        // guest locks. Only commit the block shadow after a successful upload.
        auto decoded=texturePixels(texture->mode(),texture->width,texture->height,bytes.data(),bytes.size());
        const uint32_t pitch=texture->width*4;
        if (!entry.pixels.upload({decoded.data(),decoded.size(),pitch,texture->height,pitch})) return 0;
        std::copy(bytes.begin(),bytes.end(),raw.begin());
        return 1;
    })!=0;
}
#endif

bool transferPackedSurface(uint32_t handle,UploadMip mip,fo2guest::SurfaceInfo dst,std::vector<uint8_t>& bytes,bool upload) {
    if (!dst.height || bytes.empty()) return false;
    if (mip.texture) handle=mip.texture;
    else if (upload && !prepareSurfaceWrite(handle)) return false;
    return orderedResource([&]() -> uint32_t {
        const auto info=guestSurfaceInfo(handle,mip);
        if (info.width!=dst.width || info.height!=dst.height || info.format!=dst.format ||
            resourceLocks.count(lockKey(handle,mip.face*32+mip.level))) return 0;
        const auto target=uploadTarget(objects.at(handle),mip);
        const uint32_t pitch=uint32_t(bytes.size()/dst.height);
        return upload ? target.upload({bytes.data(),bytes.size(),pitch,dst.height,pitch})
                      : target.read(bytes.data(),bytes.size(),pitch);
    })!=0;
}

uint32_t guestSurfaceBitmap(uint32_t handle,const fo2guest::BitmapRect* crop,std::vector<uint8_t>& out) {
    return orderedResource([&]() -> uint32_t {
        auto it=objects.find(handle);
        if (it==objects.end() || it->second.kind!=Kind::Surface || resourceLocks.count(lockKey(handle,0)))
            return D3DERR_INVALIDCALL;
        return encodeGameBitmap(it->second.surface,crop,out);
    });
}

uint32_t fo2SetupWords(uint32_t handle,uint32_t table,uint32_t method) {
    if (!rt::enabled || !table ||
        (rt::recordingBlock && method!=60) || fo2scene::unavailable.load()) return 0;
    auto* obj=rt::cachedObject(handle);
    if (!obj || !obj->references || obj->descriptor!=table) return 0;
    if (method==60 && !sceneDeviceCurrent(handle,true)) return 0;
    return fo2guest::setupWords(uint32_t(obj->kind),method);
}

uint32_t fo2SubmitSetup(uint32_t method,const uint32_t* args) {
    const auto& obj=*rt::cachedObject(args[0]);
    if (obj.kind==Kind::D3D9) {
        auto* adapter=static_cast<AdapterHandle*>(obj.native);
        uint32_t count=0;
        auto setup=[&]{return adapterSetup(adapter,method,args,&count);};
        if (method!=16) return setup();
        const auto status=orderedResource(setup);
        if (status==D3D_OK) {
            uint32_t handle=0;
            std::memcpy(&handle,pointer(args[6]),sizeof handle);
            rt::rememberDevice(handle);
        }
        return status;
    }
    if (obj.kind==Kind::VertexShader || obj.kind==Kind::PixelShader) {
        if (method==4) return backendProgramData(obj.pipeline,pointer(args[1]),static_cast<UINT*>(pointer(args[2])));
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        auto device=objects.find(rt::deviceHandle);
        if (!args[1] || device==objects.end() || device->second.kind!=Kind::Device ||
            device->second.serial!=rt::deviceSerial) return D3DERR_INVALIDCALL;
        ++device->second.references;
        write(args[1],rt::deviceHandle);
        return D3D_OK;
    }
    auto* device=static_cast<DeviceHandle*>(obj.native);
    switch (method) {
    case 4:return device->GetAvailableTextureMem();
    case 5:return D3D_OK; // Metal has no managed resource eviction.
    case 7:return device->GetDeviceCaps(static_cast<D3DCAPS9*>(pointer(args[1])));
    case 60: {
        // The success-only setter declines a nested BeginStateBlock.
        // Return its HRESULT to D3DX without disturbing the outer block.
        uint32_t count=0,status=0;
        rt::queueBlock(method,args,&count,&status);
        return status;
    }
    case 70:return device->ValidateDevice(static_cast<DWORD*>(pointer(args[1])));
    case 86:case 91:case 106:
        return orderedResource([&]{return createGuestProgram(method,args);});
    default:throw std::logic_error("Invalid device setup operation");
    }
}

static bool textureProducerReady() {
    return rt::enabled && !rt::recordingBlock && !fo2scene::unavailable.load();
}

static bool textureWriteReady(uint32_t handle,uint32_t descriptor) {
    if (!textureProducerReady() || !descriptor) return false;
    auto* object=rt::cachedObject(handle);
    return object && object->kind==Kind::Texture && object->descriptor==descriptor;
}

// A zero return declines before consuming the call. The upper word distinguishes a successful map (status zero) from a decline.
uint64_t fo2BeginMip(uint32_t handle,uint32_t descriptor,uint32_t level,uint32_t out,uint32_t rect,uint32_t flags) {
    if (!textureWriteReady(handle,descriptor)) return 0;
    rt::dropSurfaceShadows(handle);
    ++rt::resourceStats.mipBegins;
    uint32_t status=0;
    if (!rt::beginMipWrite(handle,level,out,rect,flags)) {
        ++rt::resourceStats.orderedMaps;
        status=orderedResource([&]{return lockTexture(handle,level,out,static_cast<const RECT*>(pointer(rect)),flags);});
    }
    return (uint64_t(1)<<32)|status;
}
uint64_t fo2EndMip(uint32_t handle,uint32_t descriptor,uint32_t level) {
    if (!textureWriteReady(handle,descriptor)) return 0;
    rt::dropSurfaceShadows(handle);
    ++rt::resourceStats.mipEnds;
    uint32_t status=0;
    if (!rt::endMipWrite(handle,level))
        status=orderedResource([&]{return finishPixels(handle,level);});
    return (uint64_t(1)<<32)|status;
}

uint32_t fo2TextureLevels(uint32_t handle,uint32_t descriptor) {
    if (!textureProducerReady()) return 0;
    auto image=rt::textureImage(handle,descriptor);
    if (!image) return 0;
    ++rt::surfaceStats.levelCounts;
    return image->levels;
}

uint64_t fo2TextureExtent(uint32_t handle,uint32_t descriptor,uint32_t level) {
    if (!textureProducerReady()) return 0;
    const auto extent=rt::textureExtent(handle,descriptor,level);
    if (extent) ++rt::surfaceStats.extents;
    return extent;
}

bool fo2CopyTexture(uint32_t device,uint32_t descriptor,uint32_t source,uint32_t destination) {
    if (!sceneDeviceCurrent(device) || descriptor!=rt::deviceDescriptor ||
        !rt::copyTexture(source,destination)) return false;
    ++rt::surfaceStats.textureCopies;
    return true;
}

uint32_t fo2SurfaceWords(uint32_t handle,uint32_t table,uint32_t method) {
    if (!textureProducerReady() || !table) return 0;
    auto* obj=rt::cachedObject(handle);
    if (!obj || obj->descriptor!=table) return 0;
    if (obj->kind==Kind::Device && !sceneDeviceCurrent(handle)) return 0;
    return fo2guest::surfaceWords(uint32_t(obj->kind),method);
}

// A declined transfer has already been checked against the native storage.
// Never retry it through a COM blit or run a second lock attempt.
static uint32_t finishResource(uint32_t kind,uint32_t method,const uint32_t* args) {
    if (kind==2 && (method==30 || method==31 || method==32 || method==34))
        return D3DERR_INVALIDCALL;
    return orderedResource([&]() -> uint32_t {
        auto& obj=objects.at(args[0]);
        if (uint32_t(obj.kind)!=kind) return D3DERR_INVALIDCALL;
        if ((kind==6 || kind==7) && (method==11 || method==12))
            return bufferAccess(kind,method,obj,args);
        if (kind==2 && (method==26 || method==27)) {
            if (!args[5] || args[6]) return D3DERR_INVALIDCALL;
            const auto buffer=createGeometryHandle(method==27,args[1],args[2],args[3]);
            write(args[5],buffer);
            return buffer ? D3D_OK : D3DERR_INVALIDCALL;
        }
        throw std::logic_error("Unexpected ordered resource operation");
    });
}

uint64_t fo2SubmitSurface(uint32_t method,const uint32_t* args) {
    auto* obj=rt::cachedObject(args[0]);
    if (!obj) return 0;
    const auto kind=uint32_t(obj->kind);
    uint32_t count=fo2guest::surfaceWords(kind,method),status=0;
    if (!count) return 0;
    auto& stats=rt::surfaceStats;
    bool handled=false;
    if (kind==2) {
        handled=method==31 ? rt::queueTextureCopy(args,&count,&status)
                           : rt::queueSurfaceDevice(method,args,&count,&status);
        if (handled) {
            if (method==31) ++stats.copies;
            else if (method==38 || method==40) ++stats.targets;
            else ++stats.transfers;
        }
        if (!handled && (method==38 || method==40)) {
            auto* device=static_cast<DeviceHandle*>(obj->native);
            status=orderedResource([&]{return queryGuestTarget(device,method,args);});
            if (status==D3D_OK) rt::noteSurfaceQuery(method,args);
            ++stats.targets;
            handled=true;
        }
    } else if (method==13 && (kind==3 || kind==4)) {
        status=backendImage(obj->texture)->levels;
        ++stats.queries;
        handled=true;
    } else if (method==13 || method==14) {
        handled=rt::surfaceLockAsync(method,args,&count,&status);
        if (!handled) {
            status=orderedResource([&]{return guestImageLock(Kind::Surface,method,args);});
            handled=true;
        }
        ++stats.locks;
    } else {
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        status=querySurfaceObject(kind,method,*obj,args);
        handled=true;
        ++(method==18 ? stats.levels : stats.queries);
    }
    if (!handled) {
        ++stats.slow;
        status=finishResource(kind,method,args);
    }
    return (uint64_t(count*4)<<32) | status;
}

// The high word restores EBP for register calls or advances ESP for
// split calls. Zero declines before touching any lock or upload state.
uint64_t fo2SubmitResource(uint32_t table,uint32_t method,const uint32_t* args,bool direct) {
    if (!rt::enabled || rt::recordingBlock ||
        fo2scene::unavailable.load()) return 0;
    auto* obj=rt::cachedObject(args[0]);
    if (!obj || !obj->descriptor || (!direct && table!=obj->descriptor)) return 0;
    const auto savedTable=obj->descriptor;
    const auto kind=uint32_t(obj->kind);
    // A synchronous lock may return D3D_OK (zero). Preserve the consumed
    // stack size so the lift never retries a completed lock or unlock.
    uint32_t count=fo2guest::resourceWords(method),status=0;
    bool handled=false;
    auto& stats=rt::resourceStats;
    if (method==11 || method==12) {
        if (obj->kind!=Kind::VertexBuffer && obj->kind!=Kind::IndexBuffer) return 0;
        handled=method==11 ? rt::lockBufferAsync(kind,args,&count,&status)
                           : rt::unlockBufferAsync(kind,args,&count,&status);
        if (handled) ++(method==11 ? stats.locks : stats.unlocks);
    } else if (method==19 || method==20) {
        if (obj->kind!=Kind::Texture) return 0;
        rt::dropSurfaceShadows(args[0]);
        handled=rt::textureLockAsync(method,args,&count,&status);
        if (!handled) {
            status=orderedResource([&]{return guestImageLock(Kind::Texture,method,args);});
            handled=true;
        }
        ++(method==19 ? stats.rects : stats.uploads);
    } else {
        if (!sceneDeviceCurrent(args[0])) return 0;
        if (method==23 || method==25) {
            auto* device=static_cast<DeviceHandle*>(obj->native);
            if (method==25 || !rt::createTextureAsync(device,args,&count,&status)) {
                status=orderedResource([&]{return createGuestImage(device,args,method==25);});
            }
            ++stats.textures;
            handled=true;
        } else {
            if (method!=26 && method!=27) return 0;
            handled=rt::createBufferAsync(rt::deviceNative,method,args,&count,&status);
            if (handled) ++stats.buffers;
        }
    }
    if (!handled) {
        ++stats.slow;
        status=finishResource(kind,method,args);
    }
    return (uint64_t(direct ? savedTable : count*4)<<32) | status;
}

// Indirect guest calls still need stdcall stack cleanup. Route them to the
// same producers as the lifted sites. No method tokens cross the FIFO.
extern "C" void nfsGuestFramePresented();
uint32_t finishGuestGraphics(uint32_t token,const uint32_t* args,uint32_t* words) {
    const auto kind=(token-methodBase)/4096, method=((token-methodBase)%4096)/16;
    if (kind==2 && method==17) nfsGuestFramePresented();
    uint32_t result=0;
    auto* obj=rt::cachedObject(args[0]);
    if (!obj || uint32_t(obj->kind)!=kind) throw std::runtime_error("Invalid graphics receiver");
    fo2guest::inventory::record(fo2guest::inventory::Route::sync,kind,method);
    if (method==2) {
        *words=1;
        if (kind==11) rt::blockViewports.erase(args[0]);
        return orderedResource([&]{return releaseGuest(args[0]);});
    }
    if ((*words=fo2guest::setupWords(kind,method))) return fo2SubmitSetup(method,args);
    if ((*words=fo2guest::surfaceWords(kind,method))) {
        if (kind==2 && method!=38 && method!=40) return finishResource(kind,method,args);
        if (kind==5) return orderedResource([&]{return guestImageLock(Kind::Surface,method,args);});
        if (method==13) return backendImage(obj->texture)->levels;
        auto* device=static_cast<DeviceHandle*>(obj->native);
        result=orderedResource([&]{return queryGuestTarget(device,method,args);});
        if (result==D3D_OK) rt::noteSurfaceQuery(method,args);
        return result;
    }
    if (((kind==6 || kind==7) && (method==11 || method==12)) ||
        (kind==2 && (method==26 || method==27))) {
        *words=fo2guest::resourceWords(method);
        return finishResource(kind,method,args);
    }
    if (kind==2 && (method==23 || method==25)) {
        *words=fo2guest::resourceWords(method);
        auto* device=static_cast<DeviceHandle*>(obj->native);
        return orderedResource([&]{return createGuestImage(device,args,method==25);});
    }
    if (kind==3 && (method==19 || method==20)) {
        *words=fo2guest::resourceWords(method);
        return orderedResource([&]{return guestImageLock(Kind::Texture,method,args);});
    }
    if (kind==4 && (method==19 || method==20)) {
        *words=method==19 ? 6 : 3;
        rt::dropSurfaceShadows(args[0]);
        return orderedResource([&]{
            if (method==19) return lockCube(args[0],args[1],args[2],args[3],static_cast<const RECT*>(pointer(args[4])),args[5]);
            auto sub=args[1]*32+args[2];
            return finishPixels(args[0],sub);
        });
    }
    if (kind==2 && method==33) {
        *words=3;
        if (args[1]!=0) return D3DERR_INVALIDCALL;
        if (!prepareSurfaceWrite(args[2])) return D3DERR_INVALIDCALL;
        return orderedResource([&]() -> uint32_t {
            auto it=objects.find(args[2]);
            if (it==objects.end() || it->second.kind!=Kind::Surface || resourceLocks.count(lockKey(args[2],0)))
                return D3DERR_INVALIDCALL;
            return captureGameFrame(static_cast<DeviceHandle*>(obj->native),
                                    it->second.surface);
        });
    }
    if (kind==2 && method==3) {
        *words=1;
        return deviceResetPending ? D3DERR_DEVICENOTRESET : D3D_OK;
    }
    if (kind==2 && method==16) {
        *words=2;
        rt::viewportKnown=false;
        rt::dropSurfaceShadows();
        auto params=presentation(args[1]);
        result=orderedResource([&]{return static_cast<DeviceHandle*>(obj->native)->Reset(&params);});
        deviceResetPending=result==uint32_t(D3DERR_DEVICELOST);
        return result;
    }
    if (kind==2 && method==17) {
        *words=5;
        return D3DERR_DEVICELOST;
    }
    // A rejected command with a known ABI still consumes its stack words.
    if (kind==2) {
        *words=fo2guest::stateMethod(method).words;
        if (method==43) *words=7;
        if (method>=81 && method<=84) {
            constexpr uint32_t drawWords[]={4,7,5,9};
            *words=drawWords[method-81];
        }
        if (*words) return D3DERR_INVALIDCALL;
    }
    if ((*words=fo2guest::blockWords(token,method))) return D3DERR_INVALIDCALL;
    // Never guess the number of stack words for an unknown interface.
    throw std::runtime_error("Unsupported guest graphics call kind="+std::to_string(kind)+" slot="+std::to_string(method));
}

bool fo2MatchesDescriptor(uint32_t handle,uint32_t descriptor) {
    auto* obj=rt::cachedObject(handle);
    return obj && obj->references && obj->descriptor==descriptor;
}

uint32_t fo2SubmitMaterialRegisters(uint32_t device,const fo2guest::MaterialRegisters& bank,bool verify) {
    auto& stats=rt::materialRegisterStats;
    if (!sceneDeviceCurrent(device) || rt::deviceDescriptor<=1 ||
        rt::materialProbe.device || rt::registerProbe.device) {
        ++stats.declined;
        return 0;
    }
    const auto descriptor=rt::deviceDescriptor;
    if (verify) {
        rt::materialProbe={bank,device,descriptor};
    } else {
        // Only write changed groups. The pixel copy is visible to guest
        // readers even when the current program skips the pixel setter.
        if (bank.lighting) std::memcpy(pointer(bank.vertexAddress+16),bank.vertex.data()+4,48);
        if (bank.tint) {
            std::memcpy(pointer(bank.vertexAddress+80),bank.vertex.data()+20,32);
            std::memcpy(pointer(bank.pixelAddress),bank.pixel.data(),16);
        }
        // Preserve the original pixel-before-vertex update order.
        if (bank.sendPixel) rt::queueParameters(false,2,1,bank.pixel.data(),rt::commandContext);
        rt::queueParameters(true,16,7,bank.vertex.data(),rt::commandContext);
    }
    ++stats.vertex;
    stats.pixel+=bank.sendPixel;
    stats.lighting+=bank.lighting;
    stats.tint+=bank.tint;
    return verify ? 1 : descriptor;
}

extern "C" void fo2_verify_material_registers(uint32_t cx,uint32_t dx,uint32_t ax) {
    auto& p=rt::materialProbe;
    if (p.matched && p.calls==1u+p.bank.sendPixel && !ax && dx==p.descriptor &&
        cx==(p.bank.sendPixel ? p.descriptor : p.bank.cx) &&
        !std::memcmp(pointer(p.bank.pixelAddress),p.bank.pixel.data(),16))
        ++rt::materialRegisterStats.verified;
    else ++rt::materialRegisterStats.mismatch;
    p={};
}

bool fo2QueueDriverPalette(uint32_t device,const fo2guest::DriverPalette& palette) {
    if (!sceneDeviceCurrent(device) || !palette.count) return false;
    if (rt::auditPasses) {
        ++rt::passAudit.poses;
        rt::passAudit.bones+=(palette.count-5)/4;
    }
    // Preserve readback and aliases shared with non-driver materials.
    return rt::queueParameters(true,32,palette.count,palette.rows.data(),rt::commandContext);
}

uint32_t fo2SubmitRegisters(uint32_t device,const fo2guest::EffectRegisters& bank,bool verify) {
    auto& stats=rt::registerStats;
    if (!sceneDeviceCurrent(device) || rt::deviceDescriptor<=1 || rt::registerProbe.device) {
        ++stats.rejected;
        return 0;
    }
    const auto descriptor=rt::deviceDescriptor;
    using Source=fo2guest::EffectRegisters::Source;
    if (verify) {
        rt::registerProbe={device,(uint64_t(bank.dx)<<32)|descriptor};
        rt::registerProbe.bank=bank;
    } else {
        // The guest can still observe its scratch block after the call.
        if (bank.address && bank.source!=Source::Stunt) std::memcpy(pointer(bank.address),bank.data.data(),bank.count*16);
        rt::queueParameters(true,bank.first,bank.count,bank.data.data(),rt::commandContext);
    }
    if (bank.source==Source::Stunt) ++stats.stunt;
    else if (bank.source==Source::Vector) ++stats.vector;
    else ++stats.transforms;
    return verify ? 1 : descriptor;
}

extern "C" void fo2_verify_effect_registers(uint32_t cx,uint32_t dx,uint32_t ax,uint32_t stack) {
    auto& probe=rt::registerProbe;
    using Source=fo2guest::EffectRegisters::Source;
    const bool stackMatches=probe.bank.source==Source::Vector ||
        stack==probe.bank.address-(probe.bank.source==Source::Stunt ? 0x10u : 0u);
    if (probe.calls==1 && probe.matched && !ax && probe.registers==((uint64_t(dx)<<32)|cx) &&
        stackMatches) ++rt::registerStats.verified;
    else ++rt::registerStats.mismatch;
    probe={};
}

void fo2ReleaseMaterialBindings(fo2render::MaterialBindings* saved) {
    if (!rt::running.load()) return backendDestroyMaterialBindings(saved);
    rt::Cmd c{};
    c.op=rt::OpRelease;
    c.obj=saved;
    c.retire=[](void* p){backendDestroyMaterialBindings(static_cast<fo2render::MaterialBindings*>(p));};
    rt::push(c);
}

template<class Apply>
static void applyMaterialSync(uint32_t device,Apply apply) {
    rt::runOnRenderThread([&]{
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        auto it=objects.find(device);
        if (it==objects.end() || it->second.kind!=Kind::Device)
            throw std::runtime_error("Missing material device");
        apply(backendCommandContext(it->second.native));
    });
}

void fo2BindPackedMaterial(uint32_t device,const fo2guest::PackedPrograms& programs,
                           const fo2render::MaterialTextures& bound,const fo2render::MaterialBindings* bindings) {
    const bool queued=sceneDeviceCurrent(device,true);
    auto bind=[&](fo2render::CommandContext* context) {
        programs.emit(bound,backendMaterialPrograms(bindings),[&](const fo2render::StateUpdate& u) {
            using F=fo2render::StateField;
            if (u.field==F::VertexFloat || u.field==F::PixelFloat) {
                if (queued) rt::queueParameters(u.field==F::VertexFloat,u.slot,u.value,u.data,context);
                else backendApplyState(context,u);
            } else if (!rt::submitBinding(u,0,context,queued)) {
                throw std::runtime_error("Invalid packed material resource");
            }
        });
    };
    if (queued) {
        bind(rt::commandContext);
        ++rt::passStats.binds;
    } else applyMaterialSync(device,bind);
}

void fo2MaterialBindings(uint32_t device,fo2render::MaterialBindings* saved,unsigned slots,bool restore) {
    if (restore ? rt::materialScope.active() : sceneDeviceCurrent(device)) {
        if (restore) {
            rt::materialScope.end(saved);
            ++rt::passStats.ended;
        } else {
            rt::materialScope.begin(saved,slots);
            ++rt::passStats.local;
        }
        return;
    }
    // A synchronous compatibility device does not submit scene objects.
    if (restore) ++rt::passStats.restores;
    else ++rt::passStats.captures;
    applyMaterialSync(device,[&](auto* context){backendMaterialBindings(context,saved,restore);});
}

bool fo2QueueBlock(uint32_t method,const uint32_t* args) {
    // Capture/Apply validate the block handle in queueBlock. Finish must
    // be allowed to close an active recording on the current device.
    if (!sceneDeviceCurrent(method<=5 ? rt::deviceHandle : args[0],method==61)) return false;
    uint32_t count=0;
    if (!rt::queueBlock(method,args,&count,nullptr)) return false;
    ++rt::stateStats.directBlocks;
    return true;
}

bool fo2QueueState(uint32_t method,const uint32_t* args) {
    // During BeginStateBlock the queue records setters without filtering
    // them against live state. Restrict this to fields without live mirrors.
    const bool recordable=method==57 || method==65 || method==69 || method==87 ||
                          method==92 || method==94 || method==107 || method==109;
    if (!sceneDeviceCurrent(args[0],recordable)) return false;
    uint32_t count=0;
    if (!rt::queueState(fo2guest::stateMethod(method),method,args,&count,rt::commandContext)) return false;
    ++rt::stateStats.direct;
    return true;
}

uint32_t fo2CachedDeviceDescriptor(uint32_t handle) {
    // Loads are read-only even inside state block recording. The caller
    // must still validate each setter independently before queueing it.
    if (handle!=rt::deviceHandle) {
        ++rt::stateStats.otherHandles;
        return 0;
    }
    if (!rt::deviceDescriptor || !sceneDeviceCurrent(handle,true)) {
        ++rt::stateStats.tableMisses;
        return 0;
    }
    ++rt::stateStats.tableHits;
    return rt::deviceDescriptor;
}

uint32_t fo2DeviceDescriptor() { return rt::deviceDescriptor; }

uint32_t fo2SubmitDevice(uint32_t method,const uint32_t* values,int direct) {
    if (!fo2QueueState(method,values)) return 0;
    if (direct) ++rt::stateStats.noTable;
    else ++rt::stateStats.noSlot;
    return direct==2 ? 1u : rt::deviceDescriptor;
}

uint32_t fo2QueueBufferBinding(uint32_t device,bool indices,uint32_t handle,uint32_t stride) {
    if (!rt::deviceDescriptor || !sceneDeviceCurrent(device)) return 0;
    return rt::submitGeometry(indices,0,handle,0,indices ? 0 : stride,rt::commandContext,true)
        ? rt::deviceDescriptor : 0;
}

unsigned long long fo2AuditUploadSequence() { return rt::uploadSequence; }
uintptr_t fo2AuditColorTarget() {
    return rt::colorBinding.known ? uintptr_t(rt::colorBinding.storage.get()) : 0;
}
uint32_t fo2QueueMaterialBatch(uint32_t handle,const fo2scene::MaterialBatch& batch,
                               const fo2guest::DriverPalette* palette) {
    if (!rt::deviceDescriptor || !sceneDeviceCurrent(handle)) return 0;
    const auto stride=rt::shadow->buffers.streams[0].stride;
    if (!fo2guest::acceptsRange(batch,stride,rt::shadow->vscValid[3] ? rt::shadow->vsc[3] : nullptr)) return 0;
    if (rt::materialScope.active()) ++rt::passStats.localDraws;
    if (rt::appendGroup(rt::commandContext,rt::MaterialDraw{batch,palette})) {
        ++rt::groupStats.draws;
        return rt::deviceDescriptor;
    }
    rt::Cmd cmd{};
    cmd.op=rt::OpScene;
    cmd.detail=rt::ObjectScene;
    cmd.context=rt::commandContext;
    const auto* packet=rt::singlePages[rt::arenaIndex].capture(*rt::shadow,batch,rt::materialScope.publish(rt::arenaIndex),palette);
    cmd.p0=packet;
    ++rt::groupStats.singles;
    const auto& geometry=packet->objects.front().geometry;
    if (!geometry.vertices || (batch.indexed && !geometry.indices)) ++rt::groupStats.inheritedGeometry;
    rt::push(cmd);
    return rt::deviceDescriptor;
}

extern bool fo2MetalRaceActive();
extern void fo2MetalSetRaceActive(bool);
extern "C" int fo2_skip_guest_post() {
    static const bool enabled=fo2scene::postEnabled(std::getenv("FO2_SCENE_DIRECT_POST"),
        std::getenv("FO2_SCENE_HDR"),std::getenv("FO2_SCENE_UNIFIED"),std::getenv("FO2_SCENE_SHADOWS"));
    if (!enabled || !rt::enabled || !fo2scene::live() ||
        rt::recordingBlock || fo2scene::unavailable.load()) return 0;
    const bool bypass=rt::postGates[rt::arenaIndex].claim(!rt::postFailed);
    if (fo2scene::coverage::enabled()) {
        static unsigned attempts=0,skipped=0;
        skipped+=bypass;
        if (++attempts==120) {
            std::fprintf(stderr,"[FO2 POST] calls=%u bypassed=%u retained=%u\n",attempts,skipped,attempts-skipped);
            attempts=skipped=0;
        }
    }
    return bypass;
}

bool fo2QueueScene(fo2scene::Packet&& packet) {
    if (!rt::enabled || !rt::deviceNative ||
        fo2scene::unavailable.load() || packet.items.empty()) return false;
    if (rt::deviceHandleEpoch!=handlesRetiredEpoch.load(std::memory_order_acquire)) {
        auto device=rt::cachedObject(rt::deviceHandle);
        if (!device || device->kind!=Kind::Device || device->native!=rt::deviceNative) return false;
    }
    auto submission=fo2scene::Submission::resolve(std::move(packet),fo2scene::resources);
    if (!submission) return false;
    auto pass=rt::captureMeshPass();
    if (!pass) return false;
    auto& groups=rt::sceneGroups[rt::arenaIndex];
    // Race capture can submit the entire first frame between two host
    // input polls. Publish visibility before the first scene packet so
    // the producer and consumer agree on the native post pass.
    auto& gate=rt::postGates[rt::arenaIndex];
    if (groups.empty()) {
        gate.raceVisible=fo2RaceSceneVisible();
        if (gate.raceVisible && !fo2MetalRaceActive()) fo2MetalSetRaceActive(true);
    }
    submission->raceVisible=gate.raceVisible;
    if (submission->images.base && submission->lighting.valid) gate.scheduled=true;
    groups.push_back({std::move(*submission),&gate,std::move(pass)});
    rt::Cmd command{};
    command.op=rt::OpScene;
    command.detail=rt::MeshScene;
    command.context=rt::commandContext;
    command.p0=&groups.back();
    rt::push(command);
    return true;
}
#endif
