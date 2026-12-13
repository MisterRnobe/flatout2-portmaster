#include "d3d9_bridge.h"
#include "d3d9_inventory.h"
#include "buffer_bindings.h"
#include "state_update.h"
#include "draw_range.h"
#include "../scene/live.h"
#include "../scene/material_batch.h"
#include "../scene/post_gate.h"
#include "../render/reflection_mode.h"
#include "../scene/coverage.h"

#include "../render/backend.h"
#include "../render/row_upload.h"
#include "../render/command_payload.h"
#ifdef FO2_METAL
#include "guest_runtime.h"
#include "../render/ray_only_scope.h"
extern "C" int fo2OffcameraRayOnlyDraw();
extern "C" int fo2_rt_scene_enabled;
#endif
#include "runtime_log.h"
#include "dxt_shadow.h"
#include "vertex_formats.h"
#include <d3d9.h>
bool fo2DrawMaterialBatch(IUnknown*,const fo2scene::MaterialBatch&);
bool fo2DrawScene(IUnknown*,const fo2scene::Packet&,IUnknown*,IUnknown*,const std::array<IUnknown*,2>&,const std::array<IUnknown*,3>&);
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

extern "C" IDirect3D9* Direct3DCreate9(UINT sdk);
extern "C" void dxvkAndroidSetWindow(ANativeWindow* window);
extern "C" HWND dxvkAndroidGetWindowHandle();
extern "C" void dxvkAndroidSetRenderSize(uint32_t width,uint32_t height);

void setD3D9RenderSize(unsigned width,unsigned height){
    dxvkAndroidSetRenderSize(width,height);
}
#if !defined(__ANDROID__) && !defined(NFS_R36S)
extern "C" ANativeWindow* dxvkCreateTestWindow();
extern "C" void dxvkDestroyTestWindow(ANativeWindow* window);
#endif
namespace rt{void forgetBufferShadow(uint32_t address);void forgetTextureLocks(uint32_t address);}  // d3d9_render_thread.inc (R36S)
namespace {
constexpr uint32_t methodBase=0x7e000000;
enum class Kind:uint32_t {D3D9=1,Device=2,Texture=3,Cube=4,Surface=5,VertexBuffer=6,IndexBuffer=7,
    VertexShader=8,PixelShader=9,Declaration=10,StateBlock=11,Query=12,SwapChain=13,VolumeTexture=14,Volume=15};
struct Object {IUnknown* native;Kind kind;uint32_t references=1;CompressedView compressed;uint32_t parent=0;uint32_t children=0;
#ifdef FO2_METAL
    BackendGeometry* geometry=nullptr; // owned by native, retired in FIFO order
#endif
    uint32_t guestTable=0;
    uint32_t serial=0;  // unique per created guest object: a handle reused by a new object gets a new serial
};
std::recursive_mutex objectsMutex;
std::unordered_map<uint32_t,Object> objects;
// Bumped when a guest handle is retired: only then can a cached handle -> object entry (game-thread lookup caches,
// redundant-call filter, HUD recording) name something else. Creating objects does not invalidate anything (the
// game creates and releases dynamic buffers every frame; each bump used to empty every cache).
std::atomic<uint64_t> handlesRetiredEpoch{0};
// Learned draw records (src/runtime/world_cull.c) remember which texture object each recorded SetTexture bound.
// After a world section loads, the game recreates its textures, often at reused guest handles: the records
// compare serials (nfsD3dObjectSerial) whenever textureChurn moved, so a stale record is relearned instead of
// replaying a handle that now names another texture, or a vertex buffer.
std::atomic<uint32_t> textureChurn{0};  // texture objects created or retired so far
uint32_t nextObjectSerial=1;            // under objectsMutex
bool isTextureKind(Kind kind){return kind==Kind::Texture||kind==Kind::Cube||kind==Kind::VolumeTexture;}
std::map<IUnknown*,uint32_t> addresses;
void* guestBase;
uint32_t (*allocateGuest)(uint32_t);
void (*freeGuest)(uint32_t);
std::atomic<ANativeWindow*> hostWindow{nullptr};
std::atomic<bool> surfaceRequested{false},surfaceAvailable{false};
void* pointer(uint32_t address){return address?static_cast<uint8_t*>(guestBase)+address:nullptr;}
void write(uint32_t address,uint32_t value){if(!address)throw std::runtime_error("Null D3D9 output");std::memcpy(pointer(address),&value,4);}
uint32_t wrap(IUnknown* native,Kind kind){
    if(!native)return 0;
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    // Create/Get/QueryInterface return an owned reference. Keep one per
    // live handle even when the game acquires the same interface again.
    auto previous=addresses.find(native);
    if(previous!=addresses.end()){
        const auto handle=previous->second;
        ++objects.at(handle).references;
        native->Release();
        return handle;
    }
    static constexpr uint32_t sizes[]={0,17,119,22,22,17,14,14,5,5,5,6,8,10,22,11};
    // The guest object is a pointer to a method table whose entries are dispatch tokens (kind, method index).
    const uint32_t methodCount=sizes[static_cast<uint32_t>(kind)];
    const uint32_t methodTable=allocateGuest(methodCount*4),guestObject=allocateGuest(4);
    for(uint32_t method=0;method<methodCount;++method)write(methodTable+method*4,methodBase+static_cast<uint32_t>(kind)*4096+method*16);
    write(guestObject,methodTable);
    Object& created=objects.emplace(guestObject,Object{native,kind}).first->second;
    created.guestTable=methodTable;
    created.serial=nextObjectSerial++;
#ifdef FO2_METAL
    if (kind==Kind::VertexBuffer || kind==Kind::IndexBuffer)
        created.geometry=dynamic_cast<BackendGeometry*>(native);
#endif
    if (fo2scene::tracking() && (kind==Kind::VertexBuffer || kind==Kind::IndexBuffer))
        fo2scene::resources.retire(guestObject);
    if(isTextureKind(kind))textureChurn.fetch_add(1,std::memory_order_release);
    addresses.emplace(native,guestObject);return guestObject;
}
// The guest handle's kind decides the interface: D3D9 interfaces form single
// inheritance chains from IUnknown, so once the kind matches, static_cast is
// exact. dynamic_cast on every SetTexture/SetStreamSource cost ~3% of a race.
template<class T>bool kindMatches(Kind kind){
    if constexpr(std::is_same_v<T,IDirect3DSurface9>)return kind==Kind::Surface;
    else if constexpr(std::is_same_v<T,IDirect3DBaseTexture9>)return kind==Kind::Texture||kind==Kind::Cube||kind==Kind::VolumeTexture;
    else if constexpr(std::is_same_v<T,IDirect3DTexture9>)return kind==Kind::Texture;
    else if constexpr(std::is_same_v<T,IDirect3DCubeTexture9>)return kind==Kind::Cube;
    else if constexpr(std::is_same_v<T,IDirect3DVertexBuffer9>)return kind==Kind::VertexBuffer;
    else if constexpr(std::is_same_v<T,IDirect3DIndexBuffer9>)return kind==Kind::IndexBuffer;
    else if constexpr(std::is_same_v<T,IDirect3DVertexShader9>)return kind==Kind::VertexShader;
    else if constexpr(std::is_same_v<T,IDirect3DPixelShader9>)return kind==Kind::PixelShader;
    else if constexpr(std::is_same_v<T,IDirect3DVertexDeclaration9>)return kind==Kind::Declaration;
    else return false;
}
template<class T>T* nativeObject(uint32_t address){
    if(!address)return nullptr;
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    auto found=objects.find(address);
    if(found==objects.end()){
        static uint32_t warned=0;
        if(warned++<20)NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","nativeObject: handle %08x not found in D3D9 objects map",address);
        return nullptr;
    }
    if(kindMatches<T>(found->second.kind))return static_cast<T*>(found->second.native);
    auto native=dynamic_cast<T*>(found->second.native);
    if(!native){
        static uint32_t warnedMismatch=0;
        if(warnedMismatch++<20)NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"NFSU2","nativeObject: interface mismatch for handle %08x kind %u",address,static_cast<uint32_t>(found->second.kind));
        return nullptr;
    }
    return native;
}
uint32_t wrapTexture(IDirect3DBaseTexture9* texture){if(!texture)return 0;switch(texture->GetType()){case D3DRTYPE_TEXTURE:return wrap(texture,Kind::Texture);case D3DRTYPE_CUBETEXTURE:return wrap(texture,Kind::Cube);case D3DRTYPE_VOLUMETEXTURE:return wrap(texture,Kind::VolumeTexture);default:throw std::runtime_error("Unknown D3D9 base texture type");}}
template<class Release> void retireGuestObject(uint32_t address,Release release){
    std::unique_lock<std::recursive_mutex> lock(objectsMutex);
    auto found=objects.find(address);if(found==objects.end())return;
    if(found->second.references || found->second.children)return;
    const auto parent=found->second.parent;
    auto* native=found->second.native;
#if defined(NFS_R36S)
    if(found->second.kind==Kind::VertexBuffer||found->second.kind==Kind::IndexBuffer)::rt::forgetBufferShadow(address);
    if(found->second.kind==Kind::Texture)::rt::forgetTextureLocks(address);
#endif
    if (fo2scene::tracking() && (found->second.kind==Kind::VertexBuffer || found->second.kind==Kind::IndexBuffer))
        fo2scene::resources.retire(address);
    if(isTextureKind(found->second.kind))textureChurn.fetch_add(1,std::memory_order_release);
    uint32_t methodTable;std::memcpy(&methodTable,pointer(address),4);
    freeGuest(methodTable);freeGuest(address);addresses.erase(found->second.native);objects.erase(found);handlesRetiredEpoch.fetch_add(1,std::memory_order_release);
    bool lastChild=false;
    if(parent){
        auto& owner=objects.at(parent);
        lastChild=!--owner.children && !owner.references;
    }
    lock.unlock();
    release(native);
    if(lastChild)retireGuestObject(parent,release);
}
}  // namespace
extern "C" uint32_t nfsD3dTextureChurn(){return textureChurn.load(std::memory_order_acquire);}
// 0 = no such guest object
extern "C" uint32_t nfsD3dObjectSerial(uint32_t handle){
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    auto found=objects.find(handle);return found==objects.end()?0u:found->second.serial;
}
namespace {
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
// DXVK lets the CPU run at most BackBufferCount+1 frames ahead of the GPU.
// Fewer back buffers (the game's request is logged) serialise a CPU-heavy frame
// with its GPU work (Present waited 7-10 ms with the GPU 67% busy). Two
// back buffers allow DXVK's default latency of 3; the game only ever reads
// back buffer 0, so the extra buffers are invisible to it.
// Launcher "Sincronía CPU/GPU": 2 (default) or 1 for the lowest input latency.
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
    result.MultiSampleType=static_cast<D3DMULTISAMPLE_TYPE>(p[4]);result.MultiSampleQuality=p[5];result.SwapEffect=static_cast<D3DSWAPEFFECT>(p[6]);result.hDeviceWindow=dxvkAndroidGetWindowHandle();
    result.Windowed=p[8];result.EnableAutoDepthStencil=p[9];result.AutoDepthStencilFormat=static_cast<D3DFORMAT>(p[10]);result.Flags=p[11];result.FullScreen_RefreshRateInHz=p[12];result.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;return result;
}
#include "d3d9_locks.inc"
bool compressedFormat(D3DFORMAT format){return format>=D3DFMT_DXT1&&format<=D3DFMT_DXT5;}
D3DFORMAT nativeTextureFormat(IDirect3DDevice9* device,D3DFORMAT format,DWORD usage,D3DRESOURCETYPE type){
    if(!compressedFormat(format)||(usage&(D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL)))return format;
    if(forceCpuTextures.load())return D3DFMT_A8B8G8R8;
    IDirect3D9* d3d=nullptr;D3DDEVICE_CREATION_PARAMETERS parameters{};D3DDISPLAYMODE mode{};
    if(FAILED(device->GetDirect3D(&d3d)))return format;
    device->GetCreationParameters(&parameters);d3d->GetAdapterDisplayMode(parameters.AdapterOrdinal,&mode);
    HRESULT supported=d3d->CheckDeviceFormat(parameters.AdapterOrdinal,parameters.DeviceType,mode.Format,usage,type,format);d3d->Release();
    return SUCCEEDED(supported)?format:D3DFMT_A8B8G8R8;
}
void describeOriginal(uint32_t address,D3DSURFACE_DESC* desc){auto view=compressionView(address);if(view.texture&&desc)desc->Format=static_cast<D3DFORMAT>(view.texture->format);}
}
void setD3D9Compatibility(bool cpuTextures,unsigned backBuffers){
    forceCpuTextures=cpuTextures;configuredBackBuffers=backBuffers<1?1u:backBuffers>3?3u:backBuffers;
}
void configureD3D9Bridge(void* base,uint32_t (*allocator)(uint32_t),void (*deallocator)(uint32_t)){
    guestBase=base;allocateGuest=allocator;freeGuest=deallocator;
#ifdef __ANDROID__
    // android_main provides a writable private cache before creating DXVK.
    // Other bring-up callers can still run without a writable working directory.
    if(!std::getenv("DXVK_STATE_CACHE_PATH"))setenv("DXVK_STATE_CACHE","0",1);
    setenv("DXVK_LOG_PATH","none",1);
#endif
#if !defined(__ANDROID__) && !defined(NFS_R36S)
    if(std::getenv("NFS_D3D9_TEST_DISPLAY")){auto window=dxvkCreateTestWindow();if(!window)throw std::runtime_error("Xlib test display unavailable");setD3D9HostWindow(window);acknowledgeD3D9Surface(true);}
#endif
}
#if defined(NFS_R36S)
namespace rt {void stop();void runOnRenderThread(std::function<void()> fn);}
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
    for(auto& lock:resourceLocks)freeGuest(lock.second.guest);resourceLocks.clear();
    for(uint32_t kind=15;kind;--kind)for(auto it=objects.begin();it!=objects.end();){
        if(static_cast<uint32_t>(it->second.kind)!=kind){++it;continue;}
        auto object=it->second;object.native->Release();
        uint32_t table;std::memcpy(&table,pointer(it->first),4);freeGuest(table);freeGuest(it->first);addresses.erase(object.native);it=objects.erase(it);
    }
    surfaceRequested=false;surfaceAvailable=false;
#if !defined(__ANDROID__) && !defined(NFS_R36S)
    if(std::getenv("NFS_D3D9_TEST_DISPLAY")){auto window=hostWindow.load();setD3D9HostWindow(nullptr);dxvkDestroyTestWindow(window);}
#endif
}
void setD3D9HostWindow(ANativeWindow* window){
    hostWindow=window;
    dxvkAndroidSetWindow(window);
}
bool d3d9RequestsSurface(){return surfaceRequested;}
void acknowledgeD3D9Surface(bool available){surfaceAvailable=available;}
#if defined(NFS_R36S)
namespace rt {void start();void runOnRenderThread(std::function<void()> fn);void stop();}
#endif
uint32_t createGuestD3D9(uint32_t sdk){
    fo2guest::inventory::record(fo2guest::inventory::Route::factory,0,0);
#if defined(NFS_R36S)
    rt::start();
    uint32_t created=0;
    rt::runOnRenderThread([&]{auto native=Direct3DCreate9(sdk);created=wrap(native,Kind::D3D9);});
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","Direct3DCreate9 sdk=%u (render thread)",sdk);
    return created;
#else
    auto native=Direct3DCreate9(sdk);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","DXVK native Direct3DCreate9 sdk=%u",sdk);
    return wrap(native,Kind::D3D9);
#endif
}
// Logs each vertex declaration type the first time the game uses it, flagging the
// ones this GPU cannot fetch (see vertex_formats.h): the evidence for stretched geometry.
void noteVertexDeclaration(const D3DVERTEXELEMENT9* elements){
    static bool seen[32]{};
    for(unsigned i=0;elements&&i<64&&elements[i].Stream!=0xff;++i){
        unsigned type=elements[i].Type;
        if(type>=32||seen[type])continue;
        seen[type]=true;
        const char* name="?";for(auto& entry:kD3DVertexFormats)if(entry.type==type)name=entry.name;
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","D3D9 game vertex type %s (usage %u)",name,unsigned(elements[i].Usage));
    }
}
// Set when DXVK could not rebuild the swap chain in Reset. DXVK's TestCooperativeLevel
// always reports D3D_OK, so the game would keep drawing on the half-reset device and
// crash (null dereference, Mali reports); until a Reset succeeds the device reads as
// lost and needing a reset, which the game handles as on Windows.
bool deviceResetPending=false;
static std::atomic<uint32_t> s_presentCount{0};
#if defined(NFS_R36S)
extern "C" uint32_t getD3D9PresentCount();   // d3d9_metal/adapter.cpp
#else
extern "C" uint32_t getD3D9PresentCount() {
    return s_presentCount.load(std::memory_order_relaxed);
}
#endif
// The caller holds objectsMutex while publishing child handles and views.
static HRESULT querySurfaceObject(uint32_t kind,uint32_t method,IUnknown* object,const uint32_t* args) {
    if (method==12 || method==17) {
        auto* desc=static_cast<D3DSURFACE_DESC*>(pointer(args[method==12 ? 1 : 2]));
        HRESULT status=kind==5 ? static_cast<IDirect3DSurface9*>(object)->GetDesc(desc) :
            kind==4 ? static_cast<IDirect3DCubeTexture9*>(object)->GetLevelDesc(args[1],desc) :
                      static_cast<IDirect3DTexture9*>(object)->GetLevelDesc(args[1],desc);
        if (SUCCEEDED(status)) describeOriginal(args[0],desc);
        return status;
    }
    const bool cube=kind==4;
    const auto level=args[cube ? 2 : 1],out=args[cube ? 3 : 2];
    if (!out) return D3DERR_INVALIDCALL;
    IDirect3DSurface9* surface=nullptr;
    HRESULT status=cube ? static_cast<IDirect3DCubeTexture9*>(object)->GetCubeMapSurface(
                              static_cast<D3DCUBEMAP_FACES>(args[1]),level,&surface)
                        : static_cast<IDirect3DTexture9*>(object)->GetSurfaceLevel(level,&surface);
    const auto address=SUCCEEDED(status) ? wrap(surface,Kind::Surface) : 0;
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
static uint32_t adapterSetup(IDirect3D9* d3d,uint32_t method,const uint32_t* args,uint32_t* argumentCount) {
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
#if !defined(NFS_R36S)
            surfaceRequested=true;auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
            while(!surfaceAvailable){if(std::chrono::steady_clock::now()>deadline)throw std::runtime_error("Android surface handover timed out");std::this_thread::sleep_for(std::chrono::milliseconds(1));}
#endif
            auto window=dxvkAndroidGetWindowHandle();
            if(!window)return D3DERR_DEVICELOST;
            D3DPRESENT_PARAMETERS parameters{};parameters.BackBufferWidth=p[0];parameters.BackBufferHeight=p[1];parameters.BackBufferFormat=static_cast<D3DFORMAT>(p[2]);parameters.BackBufferCount=hostBackBufferCount(p[3]);
            parameters.MultiSampleType=static_cast<D3DMULTISAMPLE_TYPE>(p[4]);parameters.MultiSampleQuality=p[5];parameters.SwapEffect=static_cast<D3DSWAPEFFECT>(p[6]);parameters.hDeviceWindow=window;
            parameters.Windowed=p[8];parameters.EnableAutoDepthStencil=p[9];parameters.AutoDepthStencilFormat=static_cast<D3DFORMAT>(p[10]);parameters.Flags=p[11];parameters.FullScreen_RefreshRateInHz=p[12];parameters.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
            IDirect3DDevice9* device=nullptr;HRESULT status=d3d->CreateDevice(args[1],static_cast<D3DDEVTYPE>(args[2]),window,args[4],&parameters,&device);
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","D3D9 backbuffer %ux%u CreateDevice result=%08x",parameters.BackBufferWidth,parameters.BackBufferHeight,uint32_t(status));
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

static uint32_t createGuestTexture(IDirect3DDevice9* device,const uint32_t* args) {
    if(args[8])throw std::runtime_error("Shared texture handle pending");if(!args[7])return D3DERR_INVALIDCALL;
    auto original=static_cast<D3DFORMAT>(args[5]),format=nativeTextureFormat(device,original,args[4],D3DRTYPE_TEXTURE);IDirect3DTexture9* texture=nullptr;
    HRESULT status=backendCreateTexture(device,args[1],args[2],args[3],args[4],format,static_cast<D3DPOOL>(args[6]),&texture);
    uint32_t address=SUCCEEDED(status)?wrap(texture,Kind::Texture):0;
    if(address&&format!=original){objects.at(address).compressed.texture=std::make_shared<CompressedTexture>(original,args[1],args[2],texture->GetLevelCount(),1);NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","CPU DXT fallback texture %ux%u format=%u",args[1],args[2],original);}
    write(args[7],address);return status;
}

static uint32_t createGuestCube(IDirect3DDevice9* device,const uint32_t* args) {
    if(args[7])throw std::runtime_error("Shared cube handle pending");if(!args[6])return D3DERR_INVALIDCALL;
    auto original=static_cast<D3DFORMAT>(args[4]),format=nativeTextureFormat(device,original,args[3],D3DRTYPE_CUBETEXTURE);IDirect3DCubeTexture9* texture=nullptr;
    HRESULT status=backendCreateCubeTexture(device,args[1],args[2],args[3],format,static_cast<D3DPOOL>(args[5]),&texture);
    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","D3D9 CreateCubeTexture edge=%u levels=%u usage=%08x format=%u nativeFormat=%u pool=%u status=%08x output=%08x",args[1],args[2],args[3],unsigned(original),unsigned(format),args[5],uint32_t(status),args[6]);
    uint32_t address=SUCCEEDED(status)?wrap(texture,Kind::Cube):0;
    if(address&&format!=original)objects.at(address).compressed.texture=std::make_shared<CompressedTexture>(original,args[1],args[1],texture->GetLevelCount(),6);
    write(args[6],address);return status;
}

static uint32_t queryGuestTarget(IDirect3DDevice9* device,uint32_t method,const uint32_t* args) {
    const auto out=args[method==38 ? 2 : 1];
    IDirect3DSurface9* surface=nullptr;
    auto status=method==38 ? device->GetRenderTarget(args[1],out ? &surface : nullptr)
                           : device->GetDepthStencilSurface(out ? &surface : nullptr);
    if (out) {
        const auto address=SUCCEEDED(status) ? wrap(surface,Kind::Surface) : 0;
        write(out,address);
        if (method==40) retainInitialDepthDescriptor(out,address);
    }
    return status;
}

static uint32_t createGuestProgram(IDirect3DDevice9* device,uint32_t method,const uint32_t* args) {
    const auto out=args[2];
    auto finish=[&](HRESULT status,IUnknown* native,Kind kind) {
        if (out) write(out,SUCCEEDED(status) ? wrap(native,kind) : 0);
        return uint32_t(status);
    };
    if (method==86) {
        auto elements=static_cast<const D3DVERTEXELEMENT9*>(pointer(args[1]));
        noteVertexDeclaration(elements);
        IDirect3DVertexDeclaration9* decl=nullptr;
        auto status=device->CreateVertexDeclaration(elements,out ? &decl : nullptr);
        return finish(status,decl,Kind::Declaration);
    }
    auto code=static_cast<const DWORD*>(pointer(args[1]));
    if (method==91) {
        IDirect3DVertexShader9* shader=nullptr;
        auto status=device->CreateVertexShader(code,out ? &shader : nullptr);
        return finish(status,shader,Kind::VertexShader);
    }
    IDirect3DPixelShader9* shader=nullptr;
    auto status=device->CreatePixelShader(code,out ? &shader : nullptr);
    return finish(status,shader,Kind::PixelShader);
}

static uint32_t guestImageLock(Kind kind,IUnknown* object,uint32_t method,const uint32_t* args) {
    if (kind==Kind::Texture) {
        if (method==19) return lockTexture(args[0],args[1],args[2],static_cast<const RECT*>(pointer(args[3])),args[4]);
        copyLockBack(args[0],args[1]);
        auto status=static_cast<IDirect3DTexture9*>(object)->UnlockRect(args[1]);
        releaseLock(args[0],args[1]);
        return status;
    }
    if (method==13) return lockSurface(args[0],args[1],static_cast<const RECT*>(pointer(args[2])),args[3]);
    copyLockBack(args[0],0);
    auto status=static_cast<IDirect3DSurface9*>(object)->UnlockRect();
    releaseLock(args[0],0);
    return status;
}

static uint32_t dispatchGuestD3D9Inner(uint32_t token,const uint32_t* args,uint32_t* argumentCount){
    uint32_t kind=(token-methodBase)/4096,method=((token-methodBase)%4096)/16;
    // Diagnostics: NFSU2_COM_HISTO=N prints how often each COM method was called every N presents.
    static const uint32_t histoEvery=[]{const char* e=std::getenv("NFSU2_COM_HISTO");return e?uint32_t(std::atoi(e)):0u;}();
    static uint32_t histo[4096];static uint32_t presents=0;
    if(histoEvery){histo[((token-methodBase)/16)&4095]++;
        if(kind==2&&method==17&&++presents%histoEvery==0){
            for(uint32_t i=0;i<4096;++i)if(histo[i])NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","COM histo present=%u kind=%u method=%u calls=%u",presents,i/256,i%256,histo[i]);
            std::memset(histo,0,sizeof(histo));}}
    // Diagnostics: NFSU2_COM_SEQ=<present index> logs every COM call made during that frame.
    static const int seqFrame=[]{const char* e=std::getenv("NFSU2_COM_SEQ");return e?std::atoi(e):-1;}();
    // Or on demand: creating /tmp/fo2_seq logs the next whole frame (the file is removed).
    static uint32_t seqTriggerFrame=UINT32_MAX,seqPresents=0;
    if(kind==2&&method==17&&++seqPresents%30==0&&::access("/tmp/fo2_seq",F_OK)==0){::unlink("/tmp/fo2_seq");seqTriggerFrame=seqPresents;}
    if((seqFrame>=0&&static_cast<int>(getD3D9PresentCount())==seqFrame)||seqPresents==seqTriggerFrame)
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","COM seq kind=%u method=%u obj=%08x a1=%08x a2=%08x a3=%08x",kind,method,args[0],args[1],args[2],args[3]);
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    auto found=objects.find(args[0]);
    if(found==objects.end()||static_cast<uint32_t>(found->second.kind)!=kind){
        NFS_RUNTIME_LOG(ANDROID_LOG_ERROR,"NFSU2","Invalid D3D9 COM call object=%08x token=%08x kind=%u method=%u actualKind=%u",args[0],token,kind,method,
            found==objects.end()?0:static_cast<uint32_t>(found->second.kind));
        throw std::runtime_error("Invalid guest D3D9 COM object");
    }
    auto object=found->second.native;
    // Android may replace ANativeWindow after backgrounding, even at the same
    // pointer address. Override the destination with this surface generation so
    // DXVK recreates its presenter while keeping the game's device/resources.
    if((kind==2&&method==17)||(kind==13&&method==3)){
        *argumentCount=kind==2?5:6;auto window=dxvkAndroidGetWindowHandle();
        if(!window||deviceResetPending)return D3DERR_DEVICELOST;
        auto source=static_cast<const RECT*>(pointer(args[1])),destination=static_cast<const RECT*>(pointer(args[2]));
        auto dirty=static_cast<const RGNDATA*>(pointer(args[4]));
        s_presentCount.fetch_add(1, std::memory_order_relaxed);
        return kind==2?static_cast<IDirect3DDevice9*>(object)->Present(source,destination,window,dirty):
            static_cast<IDirect3DSwapChain9*>(object)->Present(source,destination,window,dirty,args[5]);
    }
    // Log the first calls of each method; tokens span 0x7e000000..0x7e00ffff.
    static uint8_t methodCalls[4096];auto& calls=methodCalls[((token-methodBase)/16)&4095];
    if(calls<3&&++calls)NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","D3D9 COM kind=%u method=%u",kind,method);
    // Native bindings and child surfaces must not affect guest-visible counts.
    if(method==1){*argumentCount=1;return ++found->second.references;}
    if(method==2){*argumentCount=1;
        // The game's detail rebuild releases the cube parent after every face
        // lookup, although only its first Release owns a parent reference.
        // Keep the callable wrapper until the acquired faces are released.
        if(!found->second.references){
            if(found->second.children)return 0;
            throw std::runtime_error("D3D9 COM Release without owned reference");
        }
        const auto references=--found->second.references;
        if(!references)retireGuestObject(args[0],[](IUnknown* p){p->Release();});
        return references;}
    if(method==0){
        *argumentCount=3;IUnknown* result=nullptr;HRESULT status=object->QueryInterface(*static_cast<const GUID*>(pointer(args[1])),reinterpret_cast<void**>(&result));
        if(SUCCEEDED(status))write(args[2],wrap(result,found->second.kind));else write(args[2],0);return status;
    }
    if(kind==1)return adapterSetup(static_cast<IDirect3D9*>(object),method,args,argumentCount);
    if(kind==2){auto device=static_cast<IDirect3DDevice9*>(object);switch(method){
        case 9:{*argumentCount=2;D3DDEVICE_CREATION_PARAMETERS p{};HRESULT status=device->GetCreationParameters(&p);if(SUCCEEDED(status)){write(args[1],p.AdapterOrdinal);write(args[1]+4,p.DeviceType);write(args[1]+8,0xf0000301);write(args[1]+12,p.BehaviorFlags);}return status;}
        case 13:{*argumentCount=3;auto p=presentation(args[1]);IDirect3DSwapChain9* result=nullptr;HRESULT status=device->CreateAdditionalSwapChain(&p,&result);write(args[2],SUCCEEDED(status)?wrap(result,Kind::SwapChain):0);return status;}
        case 16:{*argumentCount=2;auto p=presentation(args[1]);HRESULT status=D3DERR_DEVICELOST;
            // DXVK throws (DxvkError) when it cannot rebuild the swap chain; Windows
            // would report a lost device, which the game retries (Mali G615 report).
            // The old Android window can stay busy for a moment: retry once before giving up.
            for(int attempt=0;attempt<2;++attempt){
                try{status=device->Reset(&p);break;}catch(...){
                    NFS_RUNTIME_LOG(ANDROID_LOG_ERROR,"NFSU2","D3D9 Reset raised a DXVK error (attempt %d)",attempt+1);status=D3DERR_DEVICELOST;
                    if(!attempt)std::this_thread::sleep_for(std::chrono::milliseconds(100));}
            }
            deviceResetPending=status==D3DERR_DEVICELOST;
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","D3D9 Reset backbuffer %ux%u result=%08x",p.BackBufferWidth,p.BackBufferHeight,uint32_t(status));return status;}
        case 23:*argumentCount=9;return createGuestTexture(device,args);
        case 25:*argumentCount=8;return createGuestCube(device,args);
#include "d3d9_device_methods.inc"
    }}
    if ((kind==5 && method==12) || ((kind==3 || kind==4) && (method==17 || method==18))) {
        *argumentCount=fo2guest::surfaceWords(kind,method);
        return querySurfaceObject(kind,method,object,args);
    }
    if(kind==3 && (method==19 || method==20)){
        *argumentCount=method==19 ? 5 : 2;
        return guestImageLock(Kind::Texture,object,method,args);
    }
    if(kind==4){auto texture=static_cast<IDirect3DCubeTexture9*>(object);
        if(method==19){*argumentCount=6;return lockCube(args[0],args[1],args[2],args[3],static_cast<const RECT*>(pointer(args[4])),args[5]);}
        if(method==20){*argumentCount=3;uint32_t subresource=args[1]*32+args[2];copyLockBack(args[0],subresource);HRESULT status=texture->UnlockRect(static_cast<D3DCUBEMAP_FACES>(args[1]),args[2]);releaseLock(args[0],subresource);return status;}}
    if(kind==5 && (method==13 || method==14)){
        *argumentCount=method==13 ? 4 : 1;
        return guestImageLock(Kind::Surface,object,method,args);
    }
    if(kind==6||kind==7){
        if(method==11){*argumentCount=5;return kind==6?lockBuffer<IDirect3DVertexBuffer9,D3DVERTEXBUFFER_DESC>(args[0],args[1],args[2],args[3],args[4]):lockBuffer<IDirect3DIndexBuffer9,D3DINDEXBUFFER_DESC>(args[0],args[1],args[2],args[3],args[4]);}
        if(method==12){*argumentCount=1;copyLockBack(args[0],0);
            if (fo2scene::tracking()) {
                auto& l=resourceLocks.at(lockKey(args[0],0));
                if (!(l.flags&D3DLOCK_READONLY))
                    fo2scene::resources.upload(args[0],kind==7,l.bufferSize,l.bufferOffset,l.native,l.size,
                        l.flags&D3DLOCK_DISCARD,l.dynamic);
            }
            HRESULT status=kind==6?static_cast<IDirect3DVertexBuffer9*>(object)->Unlock():static_cast<IDirect3DIndexBuffer9*>(object)->Unlock();releaseLock(args[0],0);return status;}}
#include "d3d9_resource_methods.inc"
    throw std::runtime_error("D3D9 guest method pending: kind="+std::to_string(kind)+" slot="+std::to_string(method));
}

#include "d3d9_render_thread.inc"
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
void fo2CheckMetalDXTUploadCPU(IDirect3DTexture9* texture){
    const uint8_t red[]={0,248,0,0,0,0,0,0};
    auto shadow=std::make_shared<CompressedTexture>(D3DFMT_DXT1,4,4,1,1);
    std::weak_ptr<CompressedTexture> lifetime=shadow;
    rt::Cmd upload{};
    upload.op=rt::OpTexUpload;
    upload.obj=texture;
    upload.a[1]=sizeof red;
    upload.p0=rt::copyData(red,sizeof red);
    rt::prepareDecode(upload,shadow,false);
    shadow.reset();
    if(lifetime.expired())throw std::runtime_error("DXT shadow retired before upload");
    rt::exec(upload);
    if(!lifetime.expired())throw std::runtime_error("DXT shadow retained after upload");
}
// Drive the producer and consumer separately to guarantee that the guest
// retires its blocks before any of the recorded commands are consumed.
void fo2CheckMetalBridgeState(IDirect3DDevice9* device){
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
    device->AddRef();
    auto handle=wrap(device,Kind::Device);
    auto call=[](uint32_t kind,uint32_t method,uint32_t self,uint32_t a=0,uint32_t b=0,uint32_t c=0){
        uint32_t args[10]={self,a,b,c},count=0,result=0;
        if(!rt::tryDeferImpl(kind,method,args,&count,&result) || !count)
            throw std::runtime_error("Unexpected synchronous state dispatch");
        return result;
    };
    auto consume=[]{
        while(rt::tail!=rt::head){
            auto i=rt::tail.load();
            rt::exec(rt::queue[i]);rt::tail=i+1;
        }
    };
    const auto out=allocateGuest(4);
    DWORD previous=0;
    device->GetRenderState(D3DRS_CULLMODE,&previous);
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
    auto* buffer=backendCreateGeometry(false,64,D3DUSAGE_DYNAMIC,0,D3DPOOL_DEFAULT);
    auto vb=wrap(buffer,Kind::VertexBuffer);
    backendBindStream(device,2,static_cast<IDirect3DVertexBuffer9*>(buffer),4,16);
    const auto offset=allocateGuest(4),stride=allocateGuest(4);
    uint32_t query[]={handle,2,out,offset,stride},words=0,status=0;
    if(!rt::tryDeferImpl(2,101,query,&words,&status) || words!=5 || status ||
       guest[out/4]!=vb || guest[offset/4]!=4 || guest[stride/4]!=16 ||
       objects.at(vb).references!=2 || call(2,64,handle,16,out)!=uint32_t(D3DERR_INVALIDCALL) ||
       guest[out/4]!=0)
        throw std::runtime_error("Native stream query ownership or bounds failed");
    backendBindStream(device,2,nullptr,0,0);
    uint32_t release[]={vb,0,0,0};
    dispatchGuestD3D9Inner(methodBase+6*4096+2*16,release,&words);
    dispatchGuestD3D9Inner(methodBase+6*4096+2*16,release,&words);
    device->SetRenderState(D3DRS_CULLMODE,previous);
    --objects.at(handle).references;
    retireGuestObject(handle,[](IUnknown* p){p->Release();});
    delete[] rt::queue;rt::queue=nullptr;rt::head=0;rt::tail=0;
    rt::deviceNative=nullptr;rt::deviceHandle=rt::deviceTable=rt::deviceSerial=0;rt::forgetShadow();
    guestBase=nullptr;allocateGuest=nullptr;freeGuest=nullptr;
    std::puts("[Metal check] FIFO state recording, live reads, snapshot and early retirement passed");
}
// Exercise the real hold/retirement queue without creating a device.
// The mock models a surface owned by a binding and by its texture container.
int fo2CheckMetalBridgeResetCPU(){
    if(!objects.empty()||rt::running.load()||!rt::heldSurfaces.empty())
        throw std::runtime_error("Reset bridge CPU test requires an idle bridge");
    struct CounterObject : IUnknown {
        std::atomic<ULONG> refs{1};std::atomic<unsigned>& destroyed;IUnknown* parent;
        CounterObject(std::atomic<unsigned>& d,IUnknown* p=nullptr):destroyed(d),parent(p){if(parent)parent->AddRef();}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID,void** out) override {if(!out)return E_POINTER;*out=this;AddRef();return S_OK;}
        ULONG STDMETHODCALLTYPE AddRef() override {return ++refs;}
        ULONG STDMETHODCALLTYPE Release() override {auto n=--refs;if(!n){if(parent)parent->Release();++destroyed;delete this;}return n;}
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
    surface->AddRef(); // the render target binding; Reset drops it after queued holds
    bool binding=true;
    auto cleanup=[&]{
        // Only this test's objects exist; do not dereference retired native pointers.
        if(!destroyed.load()){while(rt::tail.load()!=rt::head.load()){
            auto i=rt::tail.load();rt::exec(rt::queue[i&(rt::queueSize-1)]);rt::tail=i+1;}}
        if(binding){binding=false;surface->Release();}
        objects.clear();addresses.clear();handlesRetiredEpoch.fetch_add(1,std::memory_order_release);
        rt::enabled=savedEnabled;
        rt::heldSurfaces.clear();delete[] rt::queue;rt::queue=savedQueue;
        rt::head=savedHead;rt::tail=savedTail;guestBase=savedBase;allocateGuest=savedAllocate;freeGuest=savedFree;
    };
    try{
        parent->AddRef(); // simulate a second owned result from Get*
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
                            Kind::StateBlock,Kind::Declaration,Kind::D3D9}) {
                const auto before=retired.load();
                auto* temporary=new CounterObject(retired);
                const auto h=wrap(temporary,kind);
                const auto table=objects.at(h).guestTable;
                if (kind==Kind::Surface) rt::plainSurfaces[h]=temporary;
                if (fo2ResourceRef(h,true)!=(uint64_t(table)<<32) || rt::cachedObject(h) ||
                    rt::plainSurfaces.count(h) || retired.load()!=before || rt::head.load()!=1)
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
        uint32_t args[4]={parentHandle};
        const auto releaseParent=methodBase+3*4096+2*16;
        if(dispatchGuestD3D9Inner(releaseParent,args,&count)!=0 || count!=1 ||
           dispatchGuestD3D9Inner(releaseParent,args,&count)!=0 ||
           rt::head.load() || !objects.count(parentHandle) || parent->refs!=2)
            throw std::runtime_error("Live child lost its parent handle");
        // The guest may overwrite the source and retire a handle before
        // rendering begins. Only the FIFO owns the wrapper at that point.
        for (bool index:{false,true}) {
            auto* native=backendCreateGeometry(index,16,D3DUSAGE_DYNAMIC,index ? D3DFMT_INDEX16 : 0,D3DPOOL_DEFAULT);
            auto handle=wrap(native,index ? Kind::IndexBuffer : Kind::VertexBuffer);
            auto& o=objects.at(handle);
            if(!o.geometry || o.geometry->indexBytes!=(index ? 2u : 0u))
                throw std::runtime_error("Missing native geometry binding");
            auto storage=o.geometry->data;
            rt::BufferShadow sh;
            sh.size=16;sh.offset=4;sh.lockSize=4;sh.flags=D3DLOCK_DISCARD;
            uint8_t bytes[]={1,2,3,4};
            rt::queueBufferUpload(o.geometry,sh,bytes);
            bytes[0]=9;
            sh.offset=8;sh.flags=D3DLOCK_NOOVERWRITE;
            rt::queueBufferUpload(o.geometry,sh,bytes);
            rt::enabled=true;
            checkRefs(handle);
            --o.references;
            rt::retireQueued(handle);
            if (fo2ResourceRef(handle,false)) throw std::runtime_error("Retired buffer accepted AddRef");
            rt::enabled=savedEnabled;
            while(rt::tail.load()!=rt::head.load()){
                auto i=rt::tail.load();rt::exec(rt::queue[i&(rt::queueSize-1)]);rt::tail=i+1;
            }
            if(storage->version!=3 || storage->bytes[4]!=1 || storage->bytes[8]!=9 ||
               storage->bytes[3] || storage->bytes[12] || storage.use_count()!=1)
                throw std::runtime_error("Queued geometry lost data or retained a retired handle");
        }
        rt::head=0;rt::tail=0;freed.clear();
        std::puts("[Metal check] CPU geometry: direct references and queued copies survive guest retirement");
        // Same guest handle AND same native address can denote a new object.
        // A video-sized shadow must not survive into a reused small cube face.
        rt::SurfaceShadow stale;
        stale.guest=allocateGuest(64);stale.native=surface;stale.serial=objects.at(surfaceHandle).serial;
        rt::surfaceShadows.emplace(surfaceHandle,stale);
        rt::sweepSurfaceShadows();
        if(rt::surfaceShadows.size()!=1)throw std::runtime_error("Live surface shadow was discarded");
        ++objects.at(surfaceHandle).serial;
        rt::sweepSurfaceShadows();
        if(!rt::surfaceShadows.empty()||freed.size()!=1||freed.back()!=stale.guest)
            throw std::runtime_error("Reused surface address retained stale upload layout");
        freed.clear();
        std::puts("[Metal check] CPU surfaces: same guest/native address with new serial discards stale pixel shadow");
        rt::holdSurface(surfaceHandle);
        --objects.at(surfaceHandle).references;
        if(!rt::cachedObject(surfaceHandle))throw std::runtime_error("Reset CPU surface lookup failed");
        rt::releaseHeldSurfaces();
        if(!objects.empty()||!addresses.empty()||!rt::heldSurfaces.empty()||
           freed.size()!=4||rt::cachedObject(surfaceHandle)||rt::head.load()!=2 || rt::queue[0].obj!=surface || rt::queue[1].obj!=parent)
            throw std::runtime_error("Reset retained a zero-reference surface/parent wrapper");
        rt::exec(rt::queue[0]);rt::tail=1;
        rt::exec(rt::queue[1]);rt::tail=2;
        if(destroyed.load())throw std::runtime_error("Reset hold release destroyed a still-bound surface");
        binding=false;surface->Release();
        if(destroyed.load()!=2)throw std::runtime_error("Reset binding/parent ownership did not retire cleanly");
        cleanup();
        std::puts("[Metal check] CPU reset: held surfaces/parents retired, cached handles invalidated, binding ownership preserved");
        return 0;
    }catch(...){cleanup();throw;}
}
#endif


#if defined(FO2_METAL) && defined(__APPLE__)
static CompressedView startupSurfaceView(uint32_t address) {
    auto object = objects.find(address);
    if (object == objects.end() || object->second.kind != Kind::Surface ||
        !object->second.parent || resourceLocks.count(lockKey(address, 0))) return {};
    auto view = object->second.compressed;
    if (!view.texture || view.level != 0 || view.face != 0 || view.texture->faces != 1 ||
        view.texture->width != 2048 || view.texture->height != 2048) return {};
    return view;
}
uint32_t startupSurfaceFormat(uint32_t address) {
    std::lock_guard<std::recursive_mutex> guard(objectsMutex);
    auto view = startupSurfaceView(address);
    return view.texture ? view.texture->format : 0;
}
bool transferStartupSurface(uint32_t address, uint32_t format, uint8_t* bytes, bool upload) {
    bool success = false;
    rt::runOnRenderThread([&]{
        std::lock_guard<std::recursive_mutex> guard(objectsMutex);
        auto view = startupSurfaceView(address);
        if (!view.texture || view.texture->format != format) return;
        auto& blocks = view.texture->bytes(0, 0);
        if (!upload) {
            std::memcpy(bytes, blocks.data(), blocks.size());
            success = true;
            return;
        }
        // Use the ordinary compressed LockRect/UnlockRect path to update both
        // the guest-visible DXT blocks and the decoded Metal texture.
        const uint32_t output = allocateGuest(8);
        if (!output) return;
        const HRESULT result = lockSurface(address, output, nullptr, D3DLOCK_DISCARD);
        freeGuest(output);
        if (FAILED(result)) return;
        auto& lock = resourceLocks.at(lockKey(address, 0));
        std::memcpy(pointer(lock.guest), bytes, blocks.size());
        copyLockBack(address, 0);
        auto* surface = static_cast<IDirect3DSurface9*>(objects.at(address).native);
        success = SUCCEEDED(surface->UnlockRect());
        releaseLock(address, 0);
    });
    return success;
}
#endif

bool dispatchGuestD3D9TryDefer(uint32_t token,const uint32_t* args,uint32_t* argumentCount,uint32_t* result){
#if defined(NFS_R36S)
    if(!rt::enabled)return false;
    uint32_t kind=(token-methodBase)/4096,method=((token-methodBase)%4096)/16;
    return rt::tryDefer(kind,method,args,argumentCount,result);
#else
    (void)token;(void)args;(void)argumentCount;(void)result;return false;
#endif
}

// Diagnostics: NFSU2_COM_FAILS=1 logs COM calls whose result looks like a failing HRESULT.
extern "C" void nfsGuestFramePresented();   // guest_kernel.inc: the game's clock, held back on slow frames
uint32_t dispatchGuestD3D9(uint32_t token,const uint32_t* args,uint32_t* argumentCount){
    uint32_t result;
    if(token==methodBase+2*4096+17*16)nfsGuestFramePresented();   // IDirect3DDevice9::Present
#if defined(NFS_R36S)
    if(rt::enabled){
        uint32_t kind=(token-methodBase)/4096,method=((token-methodBase)%4096)/16;
        if(rt::tryDefer(kind,method,args,argumentCount,&result))return result;
        fo2guest::inventory::record(fo2guest::inventory::Route::sync,kind,method);
        result=rt::syncCall(token,args,argumentCount);
        if(kind==2&&(method==38||method==40)&&result==D3D_OK)rt::noteSurfaceQuery(method,args);  // later queries answered at once
    }else
#endif
    {
        fo2guest::inventory::record(fo2guest::inventory::Route::sync,(token-methodBase)/4096,((token-methodBase)%4096)/16);
        result=dispatchGuestD3D9Inner(token,args,argumentCount);
    }
    static const bool logFails=std::getenv("NFSU2_COM_FAILS")!=nullptr;
    if(logFails&&(result&0x80000000u)){
        uint32_t kind=(token-methodBase)/4096,method=((token-methodBase)%4096)/16;
        static uint32_t seen[4096];auto& n=seen[((token-methodBase)/16)&4095];
        if(n++<5)NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","COM FAIL kind=%u method=%u result=%08x a1=%08x a2=%08x a3=%08x",kind,method,result,args[1],args[2],args[3]);
    }
    return result;
}

#if defined(FO2_METAL) && defined(NFS_R36S)
static bool sceneDeviceCurrent(uint32_t handle,bool allowRecording=false) {
    if (!rt::enabled || !rt::deviceNative || handle!=rt::deviceHandle || !rt::shadow ||
        rt::hudRecording || rt::capActive || (!allowRecording && rt::recordingBlock) || fo2scene::unavailable.load()) return false;
    if (rt::deviceHandleEpoch==handlesRetiredEpoch.load(std::memory_order_acquire)) return true;
    auto device=rt::cachedObject(handle);
    return device && device->kind==Kind::Device && device->native==rt::deviceNative && device->serial==rt::deviceSerial;
}

// BeginScene and EndScene already succeed without queueing anything in
// queueDeviceCall. Metal pass boundaries follow render targets and clears.
// Preserve the lifted table register and leave capture paths untouched.
uint32_t fo2SceneBoundary(uint32_t device) {
    return !rt::passMode && sceneDeviceCurrent(device) ? rt::deviceTable : 0;
}

uint32_t fo2ClearFrame(uint32_t device,uint32_t flags,uint32_t color,uint32_t depthBits) {
    if (rt::passMode || !rt::deviceTable || !sceneDeviceCurrent(device)) return 0;
    fo2render::ClearRegion region{0,flags,color,0,0};
    std::memcpy(&region.depth,&depthBits,sizeof region.depth);
    return rt::queueClear(rt::deviceNative,region,0,true) ? rt::deviceTable : 0;
}

uint32_t fo2PresentFrame(uint32_t device,void (*begin)()) {
    if (rt::passMode || !rt::deviceTable || !sceneDeviceCurrent(device) ||
        !dxvkAndroidGetWindowHandle()) return 0;
    const auto table=rt::deviceTable;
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

uint32_t fo2SetupWords(uint32_t handle,uint32_t table,uint32_t method) {
    if (!rt::enabled || !table || rt::passMode || rt::hudRecording || rt::capActive ||
        (rt::recordingBlock && method!=60) || fo2scene::unavailable.load()) return 0;
    auto* obj=rt::cachedObject(handle);
    if (!obj || !obj->references || obj->guestTable!=table) return 0;
    if (method==60 && !sceneDeviceCurrent(handle,true)) return 0;
    return fo2guest::setupWords(uint32_t(obj->kind),method);
}

template<class Shader> static uint32_t shaderInfo(Shader* shader,uint32_t method,const uint32_t* args) {
    if (method==4) return shader->GetFunction(pointer(args[1]),static_cast<UINT*>(pointer(args[2])));
    IDirect3DDevice9* device=nullptr;
    auto status=shader->GetDevice(args[1] ? &device : nullptr);
    if (args[1]) write(args[1],SUCCEEDED(status) ? wrap(device,Kind::Device) : 0);
    return status;
}

uint32_t fo2SubmitSetup(uint32_t method,const uint32_t* args) {
    const auto& obj=*rt::cachedObject(args[0]);
    if (obj.kind==Kind::D3D9) {
        auto* adapter=static_cast<IDirect3D9*>(obj.native);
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
    if (obj.kind==Kind::VertexShader)
        return shaderInfo(static_cast<IDirect3DVertexShader9*>(obj.native),method,args);
    if (obj.kind==Kind::PixelShader)
        return shaderInfo(static_cast<IDirect3DPixelShader9*>(obj.native),method,args);
    auto* device=static_cast<IDirect3DDevice9*>(obj.native);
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
        return orderedResource([&]{return createGuestProgram(device,method,args);});
    default:throw std::logic_error("Invalid device setup operation");
    }
}

uint32_t fo2SurfaceWords(uint32_t handle,uint32_t table,uint32_t method) {
    if (!rt::enabled || !table || rt::passMode || rt::hudRecording || rt::capActive ||
        rt::recordingBlock || fo2scene::unavailable.load()) return 0;
    auto* obj=rt::cachedObject(handle);
    if (!obj || obj->guestTable!=table) return 0;
    if (obj->kind==Kind::Device && !sceneDeviceCurrent(handle)) return 0;
    return fo2guest::surfaceWords(uint32_t(obj->kind),method);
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
            auto* device=static_cast<IDirect3DDevice9*>(obj->native);
            status=orderedResource([&]{return queryGuestTarget(device,method,args);});
            if (status==D3D_OK) rt::noteSurfaceQuery(method,args);
            ++stats.targets;
            handled=true;
        }
    } else if (method==13 && (kind==3 || kind==4)) {
        status=static_cast<IDirect3DBaseTexture9*>(obj->native)->GetLevelCount();
        ++stats.queries;
        handled=true;
    } else if (method==13 || method==14) {
        handled=rt::surfaceLockAsync(method,args,&count,&status);
        if (!handled) {
            status=orderedResource([&]{return guestImageLock(Kind::Surface,obj->native,method,args);});
            handled=true;
        }
        ++stats.locks;
    } else if (method!=18 || rt::asyncBuffersOn()) {
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        status=querySurfaceObject(kind,method,obj->native,args);
        handled=true;
        ++(method==18 ? stats.levels : stats.queries);
    }
    if (!handled) {
        ++stats.slow;
        status=dispatchGuestD3D9(methodBase+kind*4096+method*16,args,&count);
    }
    return (uint64_t(count*4)<<32) | status;
}

// The high word restores EBP for register calls or advances ESP for
// split calls. Zero declines before touching any lock or upload state.
uint64_t fo2SubmitResource(uint32_t table,uint32_t method,const uint32_t* args,bool direct) {
    if (!rt::enabled || rt::passMode || rt::hudRecording || rt::capActive || rt::recordingBlock ||
        fo2scene::unavailable.load()) return 0;
    auto* obj=rt::cachedObject(args[0]);
    if (!obj || !obj->guestTable || (!direct && table!=obj->guestTable)) return 0;
    const auto savedTable=obj->guestTable;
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
            status=orderedResource([&]{return guestImageLock(Kind::Texture,obj->native,method,args);});
            handled=true;
        }
        ++(method==19 ? stats.rects : stats.uploads);
    } else {
        if (!sceneDeviceCurrent(args[0])) return 0;
        if (method==23 || method==25) {
            auto* device=static_cast<IDirect3DDevice9*>(obj->native);
            if (method==25 || !rt::createTextureAsync(device,args,&count,&status)) {
                status=orderedResource([&]{return method==25 ? createGuestCube(device,args)
                                                             : createGuestTexture(device,args);});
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
        // Match d3dDispatchFromCallVa after the first deferred attempt.
        // Re-entering the lifted call would retry a partially prepared lock.
        ++stats.slow;
        status=dispatchGuestD3D9(methodBase+kind*4096+method*16,args,&count);
    }
    return (uint64_t(direct ? savedTable : count*4)<<32) | status;
}

bool fo2QueueBlock(uint32_t method,const uint32_t* args) {
    // Capture/Apply validate the block handle in queueBlock. Finish must
    // be allowed to close an active recording on the current device.
    if (rt::passMode || !sceneDeviceCurrent(method<=5 ? rt::deviceHandle : args[0],method==61)) return false;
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
    if (rt::passMode || !sceneDeviceCurrent(args[0],recordable)) return false;
    uint32_t count=0;
    if (!rt::queueState(fo2guest::stateMethod(method),method,args,&count,rt::deviceNative)) return false;
    ++rt::stateStats.direct;
    return true;
}

uint32_t fo2CachedDeviceTable(uint32_t handle) {
    // Loads are read-only even inside state block recording. The caller
    // must still validate each setter independently before queueing it.
    if (handle!=rt::deviceHandle) {
        ++rt::stateStats.otherHandles;
        return 0;
    }
    if (!rt::deviceTable || !sceneDeviceCurrent(handle,true)) {
        ++rt::stateStats.tableMisses;
        return 0;
    }
    ++rt::stateStats.tableHits;
    return rt::deviceTable;
}

uint32_t fo2DeviceTable() { return rt::deviceTable; }

uint32_t fo2SubmitDevice(uint32_t method,const uint32_t* values,bool direct) {
    if (!fo2QueueState(method,values)) return 0;
    if (direct) ++rt::stateStats.noTable;
    else ++rt::stateStats.noSlot;
    return rt::deviceTable;
}

uint32_t fo2QueueBufferBinding(uint32_t device,bool indices,uint32_t handle,uint32_t stride) {
    if (rt::passMode || !rt::deviceTable || !sceneDeviceCurrent(device)) return 0;
    auto* buffer=rt::cachedObject(handle);
    if (handle && (!buffer || !buffer->native ||
        buffer->kind!=(indices ? Kind::IndexBuffer : Kind::VertexBuffer))) return 0;

    // Finish validation before updating either shadow. A declined hook runs
    // the original call and must not suppress it as a duplicate.
    auto& bindings=rt::shadow->buffers;
    const auto epoch=handlesRetiredEpoch.load(std::memory_order_acquire);
    if (!indices) {
        rt::streamBind[0][0]=handle;
        rt::streamBind[0][1]=0;
        rt::streamBind[0][2]=stride;
    }
    if (indices ? bindings.redundantIndices(handle,epoch) : bindings.redundantStream(0,handle,0,stride,epoch)) {
        ++rt::filtered;
        ++rt::bindingStats.elided;
        return rt::deviceTable;
    }
    // The queued native object remains alive until the ordered final release.
    rt::Cmd cmd{};
    cmd.obj=rt::deviceNative;
    if (indices) {
        cmd.op=rt::OpBindIndices;
        cmd.obj2=buffer ? static_cast<IDirect3DIndexBuffer9*>(buffer->native) : nullptr;
        ++rt::bindingStats.indices;
    } else {
        cmd.op=rt::OpBindVertices;
        cmd.obj2=buffer ? static_cast<IDirect3DVertexBuffer9*>(buffer->native) : nullptr;
        cmd.a[0]=stride;
        ++rt::bindingStats.vertices;
    }
    ++rt::statPushed;
    rt::push(cmd);
    return rt::deviceTable;
}

uint32_t fo2QueueMaterialBatch(uint32_t handle,const fo2scene::MaterialBatch& batch) {
    const auto stride=rt::streamBind[0][2];
    if (!fo2scene::materialRoutes().accepts(stride)) return 0;
    if (!rt::deviceTable || !sceneDeviceCurrent(handle)) return 0;
    // Silhouettes and overlays may be orthographic. The render thread
    // verifies program IDs, declaration and bound targets in queue order.
    if (stride!=12 && !(stride==36 && fo2scene::materialRoutes().shadows) &&
        !(fo2scene::materialRoutes().overlays && (stride==24 || stride==28)) &&
        rt::shadow->vscValid[3]) {
        auto w=rt::shadow->vsc[3];
        if (std::fabs(w[0])+std::fabs(w[1])+std::fabs(w[2])<1e-6f) return 0;
    }
    if (stride==24 && !batch.indexed && batch.strip) {
        auto sparks=std::getenv("FO2_SPARKS");
        if (sparks && *sparks=='0') return 0;
    }
    rt::Cmd cmd{};
    cmd.op=rt::OpMaterialBatch;
    cmd.obj=rt::deviceNative;
    cmd.store(batch);
    rt::push(cmd);
    return rt::deviceTable;
}

extern bool fo2MetalRaceActive();
extern "C" int fo2_skip_guest_post() {
    static const bool enabled=fo2scene::postEnabled(std::getenv("FO2_SCENE_DIRECT_POST"),
        std::getenv("FO2_SCENE_HDR"),std::getenv("FO2_SCENE_UNIFIED"),std::getenv("FO2_SCENE_SHADOWS"));
    if (!enabled || !rt::enabled || !fo2scene::live() || fo2_rt_scene_enabled ||
        rt::hudRecording || rt::recordingBlock || rt::capActive || fo2scene::unavailable.load()) return 0;
    const bool bypass=rt::postGates[rt::arenaIndex].claim(!rt::postFailed && fo2MetalRaceActive() &&
        fo2RaceSceneVisible() && !fo2render::reflectionRTEnabled());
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
    if (!rt::enabled || rt::hudRecording || rt::capActive || !rt::deviceNative ||
        fo2scene::unavailable.load() || packet.items.empty()) return false;
    if (rt::deviceHandleEpoch!=handlesRetiredEpoch.load(std::memory_order_acquire)) {
        auto device=rt::cachedObject(rt::deviceHandle);
        if (!device || device->kind!=Kind::Device || device->native!=rt::deviceNative) return false;
    }
    IUnknown* baseColor=nullptr;
    if (auto handle=packet.material.baseColor) {
        auto texture=rt::cachedObject(handle);
        if (!texture || texture->kind!=Kind::Texture || !texture->native) return false;
        for (auto& item:packet.items) if (!item.mesh.uvOffset) return false;
        baseColor=texture->native;
    }
    IUnknown* detail=nullptr;
    if (auto handle=packet.material.detail) {
        auto texture=rt::cachedObject(handle);
        if (!baseColor || !texture || texture->kind!=Kind::Texture || !texture->native) return false;
        detail=texture->native;
    }
    std::array<IUnknown*,3> body{};
    if (packet.material.part!=fo2scene::VehiclePart::None) {
        if (!baseColor || detail || packet.material.surface.layered || packet.material.puddle) return false;
        for (auto& item:packet.items)
            if (!item.motionKey || !fo2scene::vehiclePartLayout(item.mesh)) return false;
        auto cube=rt::cachedObject(packet.material.cubes[0]);
        if (!cube || cube->kind!=Kind::Cube || !cube->native) return false;
        body[1]=cube->native;
    } else if (packet.material.surface.layered) {
        for (auto& item:packet.items)
            if (!fo2scene::bodyLayout(item.mesh)) return false;
        for (unsigned i=0;i<3;i++) {
            auto obj=rt::cachedObject(i ? packet.material.cubes[i-1] : packet.material.damage);
            if (!obj || obj->kind!=(i ? Kind::Cube : Kind::Texture) || !obj->native) return false;
            body[i]=obj->native;
        }
    }
    // Same FIFO lifetime as SetTexture. Later releases retire after the draw.
    auto& groups=rt::sceneGroups[rt::arenaIndex];
    std::array<IUnknown*,2> leaves{};
    if (packet.shadow) for (size_t i=0;i<leaves.size();++i) {
        if (auto key=packet.shadow->leafTextures[i]) {
            auto obj=rt::cachedObject(key);
            if (obj && obj->kind==Kind::Texture) leaves[i]=obj->native;
        }
    }
    auto& gate=rt::postGates[rt::arenaIndex];
    if (baseColor && packet.lighting.valid) gate.scheduled=true;
    groups.push_back({std::move(packet),baseColor,detail,leaves,body,&gate});
    rt::Cmd command{};
    command.op=rt::OpScene;
    command.obj=rt::deviceNative;
    command.p0=&groups.back();
    rt::push(command);
    return true;
}
#endif
