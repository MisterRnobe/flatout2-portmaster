// Lifted effects compiler only. Never compiled into a player.
#ifdef FO2_D3DX_LIFTED
bool tryQueueGuestGraphics(uint32_t token,const uint32_t* args,uint32_t* argumentCount,uint32_t* result){
#if defined(NFS_R36S)
    if(!rt::enabled)return false;
    uint32_t kind=(token-methodBase)/4096,method=((token-methodBase)%4096)/16;
    return rt::tryDefer(kind,method,args,argumentCount,result);
#else
    (void)token;(void)args;(void)argumentCount;(void)result;return false;
#endif
}
// Only lifted compatibility exits need the old register result.
uint32_t fo2GroupDescriptor(fo2guest::GroupContext context) {
    if (!fo2GroupCurrent(context)) return 0;
    return hostSession.context ? 1u : rt::deviceDescriptor;
}
fo2guest::GroupContext fo2ReceiverContext(uint32_t handle) {
    return handle && handle==rt::deviceHandle ? fo2GroupContext() : fo2guest::GroupContext{};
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
    if (obj.kind==Kind::VertexShader || obj.kind==Kind::PixelShader) {
        if (method==4) return fo2guest::program::queryProgram(obj.pipeline,pointer(args[1]),static_cast<UINT*>(pointer(args[2])));
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        auto device=objects.find(rt::deviceHandle);
        if (!args[1] || device==objects.end() || device->second.kind!=Kind::Device ||
            device->second.serial!=rt::deviceSerial) return D3DERR_INVALIDCALL;
        ++device->second.references;
        write(args[1],rt::deviceHandle);
        return D3D_OK;
    }
    if (obj.kind!=Kind::Device) return D3DERR_INVALIDCALL;
    auto* device=dynamic_cast<DeviceHandle*>(obj.context);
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
#endif
static bool textureProducerReady() {
    return rt::enabled && !rt::recordingBlock && !fo2scene::unavailable.load();
}

#ifdef FO2_D3DX_LIFTED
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
            auto* device=obj->context;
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
            auto* device=obj->context;
            if (method==25 || !rt::createTextureAsync(device,args,&count,&status)) {
                status=orderedResource([&]{return createGuestImage(device,args,method==25);});
            }
            ++stats.textures;
            handled=true;
        } else {
            if (method!=26 && method!=27) return 0;
            handled=rt::createBufferAsync(method,args,&count,&status);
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
uint32_t finishGuestGraphics(uint32_t token,const uint32_t* args,uint32_t* words) {
    const auto kind=(token-methodBase)/4096, method=((token-methodBase)%4096)/16;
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
        auto* device=obj->context;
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
        auto* device=obj->context;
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
            return captureGameFrame(obj->context,
                                    it->second.surface);
        });
    }
    if (kind==2 && method==3) {
        *words=1;
        return deviceResetPending ? D3DERR_DEVICENOTRESET : D3D_OK;
    }
    if (kind==2 && method==16) {
        *words=2;
        if (args[0]!=rt::deviceHandle) return D3DERR_INVALIDCALL;
        const auto status=resetFrame(args[1]);
        if (status==fo2render::ResetResult::Ready) return D3D_OK;
        return status==fo2render::ResetResult::Lost ? D3DERR_DEVICELOST : D3DERR_INVALIDCALL;
    }
    // A rejected command with a known ABI still consumes its stack words.
    if (kind==2) {
        *words=fo2guest::stateMethod(method).words;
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
    return descriptor && obj && obj->references && obj->descriptor==descriptor;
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

#endif
