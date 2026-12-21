// Method adapters for the diagnostic player and offline compiler.
namespace rt {
bool lockBufferAsync(uint32_t kind,const uint32_t* args,uint32_t* count,uint32_t* result){
    auto* object=cachedObject(args[0]);
    if (!object || uint32_t(object->kind)!=kind ||
        !mapGeometry(args[0],*object,args[1],args[2],args[3],args[4],result)) return false;
    *count=5;
    return true;
}
bool unlockBufferAsync(uint32_t kind,const uint32_t* args,uint32_t* count,uint32_t* result){
    auto* object=cachedObject(args[0]);
    if (!object || uint32_t(object->kind)!=kind || !unmapGeometry(args[0],result)) return false;
    *count=1;
    return true;
}
bool textureLockAsync(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    if (method==19) {
        if (!beginMipWrite(args[0],args[1],args[2],args[3],args[4])) return false;
        *count=5;
    } else {
        if (!endMipWrite(args[0],args[1])) return false;
        *count=2;
    }
    *result=0;
    return true;
}
bool surfaceLockAsync(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    const bool unlock=method==14;
    if(!mapSurfaceShadow(args[0],unlock,unlock?0:args[1],unlock?0:args[2],unlock?0:args[3]))return false;
    *count=unlock?1:4;
    *result=0;
    return true;
}
bool createBufferAsync(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    if(!asyncBuffersOn()||!args[5]||args[6]||!args[1]||args[1]>(16u<<20))return false;
    const auto handle=createGeometryHandle(method==27,args[1],args[2],args[3]);
    if (!handle) return false;
    write(args[5],handle);
    rememberFreshBuffer(handle,args[1],(args[2]&keys::usage::DYNAMIC)!=0);
    *count=7;*result=0;++statAsyncCreates;return true;
}
bool createTextureAsync(fo2render::CommandContext* deviceObject,const uint32_t* args,uint32_t* count,uint32_t* result){
    if (!args[7] || args[8]) return false;
    const auto handle=allocateUploadImage(deviceObject,
        {args[1],args[2],args[3],1,args[4],uint32_t(args[5]),uint32_t(args[6]),false});
    if (!handle) return false;
    write(args[7],handle);*count=9;*result=0;return true;
}
inline bool queueDeviceCall(uint32_t method,const uint32_t* args,uint32_t* count,fo2render::CommandContext* device) {
    const auto spec=fo2guest::stateMethod(method);
    if (spec.words) return queueState(spec,method,args,count,device);
    if (method==3) {
        if (deviceResetPending) return false;
        *count=1;
        return true;
    }
    if (method==77) { *count=2;return true; } // Software vertex processing is always disabled.
    if (method==51 || method==53 || method==55) {
        // Fixed-function lights and user clip planes are absent from this pipeline.
        static bool logged[3]{};
        auto& seen=logged[(method-51)/2];
        if (!seen) {
            seen=true;
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"FO2","Ignored fixed-function state slot=%u",method);
        }
        ++stateStats.legacy;*count=3;return true;
    }
    if (method<81 || method>84) return false;
    Cmd c{};c.context=device;
    {
        const bool indexed=method==82 || method==84,immediate=method>=83;
        *count=immediate ? (indexed ? 9 : 5) : (indexed ? 7 : 4);
        const auto start=immediate ? 0u : args[indexed ? 5 : 2];
        const auto n=args[immediate ? (indexed ? 4 : 2) : (indexed ? 6 : 3)];
        fo2render::DrawRange range;
        if (!fo2guest::drawRange(args[1],start,n,indexed && !immediate ? int32_t(args[2]) : 0,indexed,range))
            return false;
        if (immediate) {
            const uint32_t indexSize=!indexed ? 0 : args[6]==keys::format::INDEX16 ? 2 : args[6]==keys::format::INDEX32 ? 4 : 0;
            const auto vertices=indexed ? uint64_t(args[2])+args[3] : range.count;
            const auto data=args[indexed ? 7 : 3];
            if (!data || (indexed && !args[5]) ||
                !fo2guest::inlineGeometry(range,args[indexed ? 8 : 4],vertices,indexSize)) return false;
            copyPair(c,pointer(data),range.vertexBytes,indexed ? pointer(args[5]) : nullptr,range.indexBytes);
            shadow->buffers.streams[0]={};
            if (indexed) {
                shadow->buffers.indices.reset();
                shadow->buffers.indexValid=false;
            }
        } else {
            queueBoundDraw(device,args[1],range);
            return true;
        }
        c.op=OpDraw;c.store(fo2render::DrawPacket(range));
        c.sampling=materialScope.publish(arenaIndex);
        if (c.sampling) ++passStats.rawLocal;
    }
    push(c);return true;
}
bool readState(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    using F=fo2render::StateField;
    auto& sh=*shadow;
    fo2render::StateRead read{F::None};
    uint32_t out=0;
    Kind kind{};
    switch(method){
    case 45:read={F::Transform,0,args[1]};out=args[2];*count=3;break;
    case 50:read.field=F::Material;out=args[1];*count=2;break;
    case 64:read={F::Texture,args[1]};kind=Kind::Texture;out=args[2];*count=3;break;
    case 88:read.field=F::Declaration;kind=Kind::Declaration;out=args[1];*count=2;break;
    case 93:read.field=F::VertexProgram;kind=Kind::VertexShader;out=args[1];*count=2;break;
    case 101:
        if(!args[3] || !args[4])return false;
        read={F::Stream,args[1]};kind=Kind::VertexBuffer;out=args[2];*count=5;break;
    case 103:read={F::StreamRate,args[1]};out=args[2];*count=3;break;
    case 105:read.field=F::Indices;kind=Kind::IndexBuffer;out=args[1];*count=2;break;
    case 108:read.field=F::PixelProgram;kind=Kind::PixelShader;out=args[1];*count=2;break;
    case 97:case 99:case 112:case 114:
        read={method==97 ? F::VertexInt : method==99 ? F::VertexBool :
              method==112 ? F::PixelInt : F::PixelBool,args[1],0,args[3]};
        out=args[2];*count=4;break;
    case 48:read.field=F::Viewport;out=args[1];*count=2;break;
    case 76:read.field=F::Scissor;out=args[1];*count=2;break;
    case 58:read={F::Raster,0,args[1]};out=args[2];*count=3;break;
    case 66:case 68:
        read={method==66 ? F::TextureStage : F::Sampler,args[1],args[2]};out=args[3];*count=4;break;
    case 90:read.field=F::VertexFormat;out=args[1];*count=2;break;
    case 95:case 110:
        read={method==95 ? F::VertexFloat : F::PixelFloat,args[1],0,args[3]};out=args[2];*count=4;break;
    default:return false;
    }
    if(!out)return false;
    invalidateReplay();
    if (kind!=Kind{}) {
        BackendBinding binding;
        bool known=true;
        const auto* pipeline=read.field==F::Declaration ? &sh.decl :
                             read.field==F::VertexProgram ? &sh.vs :
                             read.field==F::PixelProgram ? &sh.ps : nullptr;
        const auto* local=read.field==F::Texture ? materialScope.texture(read.slot) : nullptr;
        if (local) binding.texture=*local;
        else if (read.field==F::Texture && read.slot<sh.textures.size() && sh.textures[read.slot].known) {
            binding.texture=sh.textures[read.slot].storage;
        } else if (pipeline && pipeline->known) {
            binding.pipeline=pipeline->storage;
        } else if (read.field==F::Indices && sh.buffers.indexValid) {
            binding.geometry=sh.buffers.indices;
        } else if (read.field==F::Stream && read.slot<sh.buffers.streams.size() &&
                   sh.buffers.streams[read.slot].valid) {
            const auto& stream=sh.buffers.streams[read.slot];
            binding.geometry=stream.storage;
            binding.offset=stream.offset;
            binding.stride=stream.stride;
        } else {
            known=false;
            ++stateStats.reads;++statSyncs;
            submitFunction([&]{
                if (!backendReadBinding(commandContext,read,binding)) *result=keys::status::INVALIDCALL;
            },false);
            if (*result) { write(out,0);return true; }
        }
        if (known) ++stateStats.cached;
        if (read.field==F::Stream) {
            write(args[3],binding.offset);
            write(args[4],binding.stride);
        }
        if (read.field==F::Texture) write(out,publishTexture(std::move(binding.texture)));
        else if (pipeline) write(out,publishProgram(std::move(binding.pipeline)));
        else write(out,publishGeometry(std::move(binding.geometry)));
        return true;
    }
    if (!readValue(read,pointer(out))) *result=keys::status::INVALIDCALL;
    return true;
}
bool queueSurfaceTransfer(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result) {
    auto* a=cachedObject(args[1]);
    auto* b=cachedObject(args[method==32 ? 2 : 3]);
    if (!a || !b || !a->surface || !b->surface || a->surface==b->surface) return false;
    auto& from=*a->surface->view;
    auto& to=*b->surface->view;
    using Transfer=fo2render::SurfaceTransfer;
    Transfer transfer{Transfer::Kind::Readback};
    if (method!=32) {
        input::Region src{},dst{};
        if (args[2]) std::memcpy(&src,pointer(args[2]),sizeof src);
        if (method==30) {
            input::Point point{};
            if (args[4]) std::memcpy(&point,pointer(args[4]),sizeof point);
            transfer=fo2guest::uploadRegion(from,args[2] ? &src : nullptr,&point);
        } else {
            if (args[4]) std::memcpy(&dst,pointer(args[4]),sizeof dst);
            transfer=fo2guest::blitRegion(from,args[2] ? &src : nullptr,to,args[4] ? &dst : nullptr,
                                         args[5]==keys::filter::LINEAR);
        }
    }
    if (!backendCanTransfer(transfer,a->surface,b->surface)) return false;
    Cmd c{};c.op=OpTransfer;c.obj=a->surface;c.obj2=b->surface;
    c.store(transfer);
    dropSurfaceShadows(0);
    *count=method==30 ? 5 : method==32 ? 3 : 6;
    push(c);*result=0;return true;
}
bool queueSurfaceDevice(uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    if(method==30||method==32||method==36){
        // A later lock of a plain readback surface waits for queued writes.
        if(method==36){
            auto* obj=cachedObject(args[0]);
            if (!obj || obj->kind!=Kind::Device) return false;
            std::lock_guard<std::recursive_mutex> lock(objectsMutex);
            *count=7;*result=createPlainSurface(obj->context,args);
            return true;}
        return queueSurfaceTransfer(method,args,count,result);
    }
    if(method==34)return queueSurfaceTransfer(method,args,count,result);
    if (asyncTargetsOn() && ((method==38 && args[1]==0) || method==40)) {
        const bool depth=method==40;
        const auto& binding=depth ? depthBinding : colorBinding;
        const auto out=args[depth ? 1 : 2];
        if (!binding.known || !out) return false;
        *count=depth ? 2 : 3;
        const auto handle=publishSurface(binding.storage);
        write(out,handle);
        if (depth) retainInitialDepthDescriptor(out,handle);
        *result=handle ? 0 : keys::status::NOTFOUND;
        return true;
    }
    return false;
}
bool queueTextureCopy(const uint32_t* args,uint32_t* count,uint32_t* result) {
    if (!copyTexture(args[1],args[2])) return false;
    *count=3;*result=0;
    return true;
}
bool tryDeferImpl(uint32_t kind,uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    *result=0;
    if(!shadow)forgetShadow();
    // Intermediate changes never leave the guest thread.
    if(method==1||method==2){
        Object* op=cachedObject(args[0]);if(!op||static_cast<uint32_t>(op->kind)!=kind)return false;
        Object& o=*op;
        if(kind==5) ++frameStats.oldSurfaceRefs;
        if(method==2&&o.references<=1){
            if (!queueLastRelease(args[0],o)) return false;
            *count=1;*result=0;return true;
        }
        if(method==1){*count=1;*result=++o.references;return true;}
        *count=1;*result=--o.references;return true;
    }
    // ImageHandle::GetLevelCount (~1 a race frame in FlatOut 2): fixed when the texture was created.
    if(kind==3&&method==13&&asyncTargetsOn()){
        Object* o=cachedObject(args[0]);
        if(o&&o->kind==Kind::Texture){*count=1;*result=backendImage(o->texture)->levels;return true;}
    }
    if(kind==2){
        // Count unexpected legacy attempts even though no slot can submit a frame.
        if (method==17) { ++frameStats.oldPresent; return false; }
        if (method==43) { ++frameStats.oldClear; return false; }
        if (!rememberDevice(args[0])) return false;
        if(method==31)return queueTextureCopy(args,count,result);
        if(method==26||method==27)return createBufferAsync(method,args,count,result);
        if(method==23)return createTextureAsync(commandContext,args,count,result);
        if(method>=59 && method<=61)return queueBlock(method,args,count,result);
        if(readState(method,args,count,result))return true;
        if(method==30 || method==32 || method==34 || method==36 || method==38 || method==40)
            return queueSurfaceDevice(method,args,count,result);
        const bool queued=queueDeviceCall(method,args,count,commandContext);
        // queueState updates the cache only for supported target slots.
        if (!queued && method==37 && !args[1]) { colorBinding={};viewportKnown=false; }
        if (!queued && method==39) depthBinding={};
        return queued;
    }
    if ((kind==5 && method==12) || ((kind==3 || kind==4) && (method==17 || method==18))) {
        auto* obj=cachedObject(args[0]);
        if (!obj || uint32_t(obj->kind)!=kind) return false;
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        *count=fo2guest::surfaceWords(kind,method);
        *result=querySurfaceObject(kind,method,*obj,args);
        return true;
    }
    if(kind==5&&(method==13||method==14))return surfaceLockAsync(method,args,count,result);
    if(kind==3&&(method==19||method==20)){dropSurfaceShadows(args[0]);return textureLockAsync(method,args,count,result);}
    if((kind==6||kind==7)&&method==11)return lockBufferAsync(kind,args,count,result);
    if((kind==6||kind==7)&&method==12)return unlockBufferAsync(kind,args,count,result);
    if(kind==11&&(method==4||method==5))return queueBlock(method,args,count,result);
    return false;
}
#ifdef FO2_D3DX_LIFTED
bool tryDefer(uint32_t kind,uint32_t method,const uint32_t* args,uint32_t* count,uint32_t* result){
    const bool ok=tryDeferImpl(kind,method,args,count,result);
    if (ok) fo2guest::inventory::record(fo2guest::inventory::Route::deferred,kind,method);
    return ok;
}
#endif
}  // namespace rt
#ifdef FO2_D3DX_LIFTED
// AddRef/Release of textures and buffers (D3DX changes a texture's count every time an effect sets it: ~1500 calls
// a frame). Last releases transfer the native owner to the shared FIFO.
// A zero result declines without changing ownership. Preserve both the
// lifted table register (high word) and the guest reference count (EAX).
uint64_t fo2ResourceRef(uint32_t handle,bool release) {
    using namespace rt;
    if (!enabled) return 0;
    auto* o=cachedObject(handle);
    if (!o || !o->descriptor || !o->references) return 0;
    const bool surface=o->kind==Kind::Surface;
    switch (o->kind) {
    case Kind::VertexShader:case Kind::PixelShader:
    case Kind::Device:case Kind::D3D9:case Kind::StateBlock:case Kind::Declaration:
    case Kind::Surface:case Kind::Texture:case Kind::Cube:
    case Kind::VertexBuffer:case Kind::IndexBuffer:break;
    default:return 0;
    }
    const auto table=uint64_t(o->descriptor)<<32;
    uint32_t refs=0;
    if (release && o->references==1) {
        // A device may own the active presentation chain. Leave its
        // final release to the synchronous teardown path.
        if (o->kind==Kind::Device || !queueLastRelease(handle,*o)) return 0;
        if (surface) ++frameStats.retired;
    } else {
        if (!release && o->references==UINT32_MAX) return 0;
        refs=release ? --o->references : ++o->references;
    }
    if (surface) ++frameStats.surfaceRefs;
    else ++(release ? referenceStats.released : referenceStats.added);
    return table | refs;
}
extern "C" int nfsD3dReferenceShortcut(uint32_t kind,uint32_t method,const uint32_t* args,uint32_t* result){
    using namespace rt;
    if(!enabled)return 0;
    Object* object=cachedObject(args[0]);if(!object||static_cast<uint32_t>(object->kind)!=kind)return 0;
    if(method==2&&object->references<=1){++referenceStats.finalRelease;return 0;}
    ++referenceStats.shortcut;
    fo2guest::inventory::record(fo2guest::inventory::Route::shortcut,kind,method);
    if(method==1){*result=++object->references;}else{*result=--object->references;}
    return 1;
}
extern "C" int nfsD3dDeviceCallShortcut(uint32_t method,const uint32_t* args,uint32_t* count){
    using namespace rt;
    if(!enabled||!shadow)return 0;
    if(args[0]!=deviceHandle||deviceHandleEpoch!=handlesRetiredEpoch.load(std::memory_order_acquire))return 0;
    if(method==23||method==26||method==27)return 0;   // Creations use the generic path.
    if(!queueDeviceCall(method,args,count,commandContext))return 0;
    fo2guest::inventory::record(fo2guest::inventory::Route::shortcut,2,method);
    return 1;
}
#endif
