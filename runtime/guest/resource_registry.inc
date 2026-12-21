namespace {
#ifdef FO2_D3DX_LIFTED
constexpr uint32_t methodBase=0x7e000000;
#endif
enum class Kind:uint32_t {D3D9=1,Device=2,Texture=3,Cube=4,Surface=5,VertexBuffer=6,IndexBuffer=7,
    VertexShader=8,PixelShader=9,Declaration=10,StateBlock=11,Query=12,SwapChain=13,VolumeTexture=14,Volume=15};
struct Object {
    fo2render::CommandContext* context;
    Kind kind;uint32_t references=1;CompressedView compressed;uint32_t parent=0;uint32_t children=0;
    // Typed pointers borrow the single storage reference held for this handle.
    std::shared_ptr<void> owner;
    bool fixture=false;
    BackendGeometry* geometry=nullptr;
    fo2render::StateSnapshot* snapshot=nullptr;
    BackendPipelineResource* pipeline=nullptr;
    BackendSurface* surface=nullptr;
    BackendTexture* texture=nullptr;
    fo2render::PixelTarget pixels;
    struct { uint32_t guest=0,offset=0,size=0,flags=0; } staging;
    const void* identity() const {
        if (texture) return texture;
        if (surface) return surface;
        if (pipeline) return pipeline;
        return owner.get();
    }
#ifdef FO2_D3DX_LIFTED
    uint32_t descriptor=0;
#else
    static constexpr uint32_t descriptor=0;
#endif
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
        if (o.fixture || !o.owner) { ++legacy; return; }
        if (o.geometry) ++geometry;
        else if (o.texture) ++(o.kind==Kind::Cube ? cubes : textures);
        else if (o.surface) ++surfaces;
        else if (o.snapshot) ++blocks;
        else if (o.pipeline) ++(o.kind==Kind::Declaration ? layouts : programs);
    }
} storageAudit;
void* pointer(uint32_t address){return address?static_cast<uint8_t*>(guestBase)+address:nullptr;}
void write(uint32_t address,uint32_t value){if(!address)throw std::runtime_error("Null graphics output");std::memcpy(pointer(address),&value,4);}
#ifdef FO2_D3DX_LIFTED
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
#endif
static uint32_t publish(Object object,bool opaque=false) {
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
        return handle;
    }
    const auto guestObject=allocateGuest(sizeof(uint32_t));
    if (!guestObject) {
        throw std::bad_alloc();
    }
    Object& created=objects.emplace(guestObject,std::move(object)).first->second;
    created.serial=nextObjectSerial++;
#ifdef FO2_D3DX_LIFTED
    // Game image keys are guest-sized for existing engine fields. Only
    // compatibility objects expose a callable descriptor in that word.
    if (!opaque) {
        auto& uses=descriptorUses[guestObject];
        if (uses>=descriptorLimit) throw std::logic_error("Reissued exhausted graphics address");
        const auto generation=((guestObject>>2)*0x9e3779b1u + uses++) & (descriptorLimit-1);
        created.descriptor=fo2_descriptor(uint32_t(kind),generation);
    }
#endif
    write(guestObject,created.descriptor);
    if (created.texture) {
        created.compressed.texture=created.texture->guestDXT;
        created.pixels={pinStorage(created.texture),0,0};
        auto image=backendImage(created.texture);
        if (image && !image->depth) fo2scene::resources.publishImage(guestObject,image,kind==Kind::Cube);
    }
    if (created.surface) created.pixels=backendSurfacePixels(created.surface);
    if (fo2scene::tracking() && created.geometry) fo2scene::resources.retire(guestObject);
    storageAudit.add(created);
    addresses.emplace(identity,guestObject);
    return guestObject;
}
static uint32_t publishGeometry(std::shared_ptr<BackendGeometry> storage,bool opaque=false) {
    if (!storage) return 0;
    Object object{nullptr,storage->indexBytes ? Kind::IndexBuffer : Kind::VertexBuffer};
    object.geometry=storage.get();
    object.owner=std::move(storage);
    return publish(std::move(object),opaque);
}
static uint32_t publishTexture(std::shared_ptr<BackendTexture> storage,bool opaque=false) {
    if (!storage) return 0;
    Object object{nullptr,backendImage(storage.get())->faces==6 ? Kind::Cube : Kind::Texture};
    object.texture=storage.get();
    object.owner=std::move(storage);
    return publish(std::move(object),opaque);
}
static uint32_t publishSurface(std::shared_ptr<BackendSurface> storage,bool opaque=false) {
    if (!storage) return 0;
    Object object{nullptr,Kind::Surface};
    object.surface=storage.get();
    object.owner=std::move(storage);
    return publish(std::move(object),opaque);
}
static uint32_t publishProgram(std::shared_ptr<BackendPipelineResource> storage,bool opaque=false) {
    using F=fo2render::StateField;
    if (!storage) return 0;
    Object object{nullptr,storage->field==F::Declaration ? Kind::Declaration :
                          storage->field==F::VertexProgram ? Kind::VertexShader : Kind::PixelShader};
    object.pipeline=storage.get();
    object.owner=std::move(storage);
    return publish(std::move(object),opaque);
}
static uint32_t publishSnapshot(std::shared_ptr<fo2render::StateSnapshot> storage) {
    Object object{nullptr,Kind::StateBlock};
    object.snapshot=storage.get();
    object.owner=std::move(storage);
    return publish(std::move(object));
}
static uint32_t createGeometryHandle(bool index,uint32_t bytes,uint32_t usage,uint32_t format) {
    if (index && format!=keys::format::INDEX16 && format!=keys::format::INDEX32) return 0;
    const unsigned width=index ? (format==keys::format::INDEX16 ? 2 : 4) : 0;
    return publishGeometry(backendAllocateGeometry(bytes,width,(usage&keys::usage::DYNAMIC)!=0));
}
template<class Release> void retireGuestObject(uint32_t address,Release release){
    std::unique_lock<std::recursive_mutex> lock(objectsMutex);
    auto found=objects.find(address);if(found==objects.end())return;
    if(found->second.references || found->second.children)return;
    const auto parent=found->second.parent;
    auto identity=found->second.identity();
    auto owner=std::move(found->second.owner);
#if defined(NFS_R36S)
    if(found->second.kind==Kind::VertexBuffer||found->second.kind==Kind::IndexBuffer)::rt::forgetBufferShadow(address);
    if(found->second.kind==Kind::Texture)::rt::forgetTextureLocks(address);
    if(found->second.kind==Kind::Device)::rt::forgetDevice(found->second.context);
#endif
    if (found->second.kind==Kind::Texture || found->second.kind==Kind::Cube ||
        found->second.kind==Kind::VertexBuffer || found->second.kind==Kind::IndexBuffer)
        fo2scene::resources.retire(address);
    if(found->second.staging.guest)freeGuest(found->second.staging.guest);
#ifdef FO2_D3DX_LIFTED
    if (found->second.descriptor) releaseDescriptor(address);
    else
#endif
        freeGuest(address);
    addresses.erase(identity);
    objects.erase(found);
    handlesRetiredEpoch.fetch_add(1,std::memory_order_release);
    bool lastChild=false;
    if(parent){
        auto& owner=objects.at(parent);
        lastChild=!--owner.children && !owner.references;
    }
    lock.unlock();
    release(std::move(owner));
    if(lastChild)retireGuestObject(parent,release);
}
void attachTextureSurface(uint32_t texture,uint32_t surface){
    if(!surface)return;
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    auto itChild=objects.find(surface);if(itChild==objects.end())return;
    auto itParent=objects.find(texture);if(itParent==objects.end())return;
    auto& child=itChild->second;
    if(!child.parent){child.parent=texture;++itParent->second.children;}
    else if(child.parent!=texture)throw std::runtime_error("graphics subresource changed parent");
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
#include "pixel_mapping.inc"
#ifndef FO2_NO_GRAPHICS_FIXTURES
#include "d3d9_locks.inc"
#endif
bool compressedFormat(uint32_t format){return format>=keys::format::DXT1&&format<=keys::format::DXT5;}
// Match the player's legacy CPU-lockable DXT path. Prepared native images
// choose their GPU format independently using the renderer texture policy.
uint32_t nativeTextureFormat(uint32_t format,uint32_t usage){
    if (!compressedFormat(format) || (usage & (keys::usage::RENDERTARGET|keys::usage::DEPTHSTENCIL))) return format;
    return keys::format::A8B8G8R8;
}
void describeOriginal(uint32_t address,input::SurfaceRecord* desc){auto view=compressionView(address);if(view.texture&&desc)desc->Format=static_cast<uint32_t>(view.texture->format);}
}
#if defined(NFS_R36S)
namespace rt {void releaseSurfaceShadows();void stop();void runOnRenderThread(std::function<void()> fn);}
#endif
static void releaseSessionResources(){
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    fo2scene::resources.clear();
#if defined(NFS_R36S)
    rt::forgetDevice(nullptr);
    rt::releaseSurfaceShadows();
#endif
    for(auto& lock:resourceLocks)freeGuest(lock.second.guest);resourceLocks.clear();
#ifdef FO2_D3DX_LIFTED
    resetDescriptors();
#endif
    for(uint32_t kind=15;kind;--kind)for(auto it=objects.begin();it!=objects.end();){
        if(static_cast<uint32_t>(it->second.kind)!=kind){++it;continue;}
        auto& object=it->second;
        addresses.erase(object.identity());
#if defined(NFS_R36S)
        if (object.geometry) rt::forgetBufferShadow(it->first);
        if (object.kind==Kind::Texture) rt::forgetTextureLocks(it->first);
#endif
        if(object.staging.guest)freeGuest(object.staging.guest);
        freeGuest(it->first);
        it=objects.erase(it);
    }
    handlesRetiredEpoch.fetch_add(1,std::memory_order_release);
}
// Log each declaration type once without pulling the Vulkan probe into Metal.
void noteVertexDeclaration(const input::VertexField* elements){
    static bool seen[32]{};
    for(unsigned i=0;elements&&i<64&&elements[i].Stream!=0xff;++i){
        unsigned type=elements[i].Type;
        if(type>=32||seen[type])continue;
        seen[type]=true;
        static constexpr const char* names[]={
            "FLOAT1","FLOAT2","FLOAT3","FLOAT4","D3DCOLOR","UBYTE4","SHORT2","SHORT4",
            "UBYTE4N","SHORT2N","SHORT4N","USHORT2N","USHORT4N","UDEC3","DEC3N","FLOAT16_2","FLOAT16_4"
        };
        const char* name=type<std::size(names)?names[type]:"?";
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","graphics game vertex type %s (usage %u)",name,unsigned(elements[i].Usage));
    }
}

static uint32_t publishMipView(uint32_t parent,const Object& object,uint32_t face,uint32_t level) {
    const auto address=publishSurface(backendMip(object.texture,face,level));
    if (address) {
        attachTextureSurface(parent,address);
        auto view=compressionView(parent);
        view.face=face;
        view.level=level;
        objects.at(address).compressed=view;
    }
    return address;
}

static int32_t querySurfaceObject(uint32_t kind,uint32_t method,const Object& object,const uint32_t* args) {
    if (method==12 || method==17) {
        auto* desc=static_cast<input::SurfaceRecord*>(pointer(args[method==12 ? 1 : 2]));
        auto target=object.pixels;
        if (kind!=5) target.level=args[1];
        const int32_t status=backendDescribe(target,desc);
        if (input::succeeded(status)) describeOriginal(args[0],desc);
        return status;
    }
    const bool cube=kind==4;
    const auto level=args[cube ? 2 : 1],out=args[cube ? 3 : 2];
    if (!out) return keys::status::INVALIDCALL;
    const auto address=publishMipView(args[0],object,cube ? args[1] : 0,level);
    const auto status=address ? 0 : keys::status::INVALIDCALL;
    write(out,address);
    return status;
}

static void setCompressedTexture(Object& object,std::shared_ptr<CompressedTexture> shadow) {
    if (object.texture) object.texture->guestDXT=shadow;
    object.compressed.texture=std::move(shadow);
}
struct ImageRequest {
    uint32_t width,height,levels,faces,usage;
    uint32_t format;
    uint32_t pool;
    bool opaque;
};

static uint32_t allocateImage(fo2render::CommandContext* device,const ImageRequest& request) {
    const auto& [width,height,levels,faces,usage,original,pool,opaque]=request;
    const auto format=nativeTextureFormat(original,usage);
    auto storage=backendAllocateTexture(device,width,height,levels,faces,usage,format,pool);
    const auto address=publishTexture(storage,opaque);
    if (address && format!=original)
        setCompressedTexture(objects.at(address),std::make_shared<CompressedTexture>(
            original,width,height,backendImage(storage.get())->levels,faces));
    return address;
}

#ifndef FO2_NO_GRAPHICS_FIXTURES
static uint32_t createGuestImage(fo2render::CommandContext* device,const uint32_t* args,bool cube) {
    const auto out=args[cube ? 6 : 7];
    if (!out || args[cube ? 7 : 8]) return keys::status::INVALIDCALL;
    const auto address=allocateImage(device,{args[1],cube ? args[1] : args[2],args[cube ? 2 : 3],
        cube ? 6u : 1u,args[cube ? 3 : 4],uint32_t(args[cube ? 4 : 5]),uint32_t(args[cube ? 5 : 6]),false});
    write(out,address);
    return address ? 0 : keys::status::INVALIDCALL;
}

static uint32_t queryGuestTarget(fo2render::CommandContext* device,uint32_t method,const uint32_t* args) {
    const auto out=args[method==38 ? 2 : 1];
    if (!out || (method==38 && args[1])) return keys::status::INVALIDCALL;
    const auto address=publishSurface(backendAttachment(device,method==40));
    write(out,address);
    if (method==40) retainInitialDepthDescriptor(out,address);
    return address ? 0 : keys::status::NOTFOUND;
}

static uint32_t createGuestProgram(uint32_t method,const uint32_t* args) {
    if (!args[2]) return fo2guest::display::invalidOutput;
    std::shared_ptr<BackendPipelineResource> storage;
    if (method==86) {
        auto elements=static_cast<const input::VertexField*>(pointer(args[1]));
        noteVertexDeclaration(elements);
        storage=fo2guest::program::readDeclaration(elements);
    } else storage=backendAllocateProgram(fo2guest::program::shaderBytes(static_cast<const uint32_t*>(pointer(args[1]))),method==91);
    write(args[2],publishProgram(std::move(storage)));
    return 0;
}

static uint32_t guestImageLock(Kind kind,uint32_t method,const uint32_t* args) {
    if (kind==Kind::Texture) {
        if (method==19) return lockTexture(args[0],args[1],args[2],static_cast<const input::Region*>(pointer(args[3])),args[4]);
        return finishPixels(args[0],args[1]);
    }
    if (method==13) return lockSurface(args[0],args[1],static_cast<const input::Region*>(pointer(args[2])),args[3]);
    return finishPixels(args[0],0);
}

// A cube parent may receive another Release while acquired faces keep it alive.
#endif
static uint32_t releaseGuest(uint32_t handle) {
    auto& object=objects.at(handle);
    if (!object.references) {
        if (object.children) return 0;
        throw std::runtime_error("Release without owned guest reference");
    }
    const auto remaining=--object.references;
    if (!remaining) {
        if (!resourceLocks.empty()) abandonGuestMappings(handle);
        retireGuestObject(handle,[](std::shared_ptr<void>){});
    }
    return remaining;
}

#ifndef FO2_NO_GRAPHICS_FIXTURES
static uint32_t createPlainSurface(fo2render::CommandContext* device,const uint32_t* args) {
    if (!args[5] || args[6]) return keys::status::INVALIDCALL;
    auto handle=publishSurface(backendPlainSurface(device,args[1],args[2],uint32_t(args[3]),uint32_t(args[4])));
    write(args[5],handle);
    return handle ? 0 : keys::status::INVALIDCALL;
}

#endif
static fo2scene::Snapshot trackGeometry(uint32_t handle,BackendGeometry* storage,
                                       uint32_t offset,const void* bytes,uint32_t count,bool discard) {
    if (!storage || !fo2scene::tracking()) return {};
    fo2content::Pack* pack=nullptr;
    bool verify=false;
#ifdef FO2_PACKED_ASSETS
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
static uint32_t stageGeometry(Object& object,uint32_t offset,uint32_t bytes,uint32_t output,uint32_t flags) {
    auto* storage=object.geometry;
    auto& span=object.staging;
    if (span.guest || !output || offset>storage->size ||
        ((flags&keys::lock::READONLY) && (flags&keys::lock::DISCARD))) return keys::status::INVALIDCALL;
    const auto size=bytes ? bytes : storage->size-offset;
    if (size>storage->size-offset) return keys::status::INVALIDCALL;
    const auto guest=allocateGuest(size ? size : 1);
    if (!guest) return keys::status::INVALIDCALL;
    if (flags&keys::lock::DISCARD) std::memset(pointer(guest),0,size);
    else if (!storage->readRange(offset,pointer(guest),size)) {
        freeGuest(guest);
        return keys::status::INVALIDCALL;
    }
    span={guest,offset,size,flags};
    write(output,guest);
    return 0;
}

static uint32_t finishGeometry(uint32_t handle,Object& object) {
    auto* storage=object.geometry;
    auto& span=object.staging;
    if (!span.guest) return keys::status::INVALIDCALL;
    if (!(span.flags&keys::lock::READONLY)) {
        const bool replace=span.flags&keys::lock::DISCARD;
        auto* bytes=pointer(span.guest);
        if (!storage->upload(span.offset,bytes,span.size,replace)) return keys::status::INVALIDCALL;
        trackGeometry(handle,storage,span.offset,bytes,span.size,replace);
    }
    freeGuest(span.guest);
    span={};
    return 0;
}

#ifndef FO2_NO_GRAPHICS_FIXTURES
static uint32_t bufferAccess(uint32_t kind,uint32_t method,Object& object,const uint32_t* args) {
    if (!object.geometry || uint32_t(object.kind)!=kind) return keys::status::INVALIDCALL;
    return method==11 ? stageGeometry(object,args[1],args[2],args[3],args[4]) : finishGeometry(args[0],object);
}
#endif
