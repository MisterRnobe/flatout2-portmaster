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
    const auto* setting=std::getenv("FO2_ASYNC_SURFACE_LOCKS");
    const bool shadow=child && !(setting && setting[0]=='0');
    uint32_t previous=0;
    rt::submitFunction([&]{
        uint32_t data[16]{};
        if (!target.read(data,sizeof data,16)) throw std::runtime_error("Missing surface baseline");
        previous=data[0];
    },false);
    for (unsigned i=1;i<=64;++i) {
        if (fo2_map_surface(handle,out,0,0)!=0 || guest[out/4]!=16 ||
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
        const auto result=fo2_unmap_surface(handle);
        rt::waitDone([&]{return probe.done.load(std::memory_order_acquire);});
        if (probe.error) std::rethrow_exception(probe.error);
        if (result!=0 || readable!=shadow || (shadow && before[0]!=previous))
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
        if (fo2_map_surface(handle,out,0,0)!=0)
            throw std::runtime_error("Missing final surface lock");
        rt::runOnRenderThread(releaseSessionResources);
    } else {
        const auto serial=objects.at(handle).serial;
        if (fo2_map_surface(handle,out,0,0)!=0 || !hasGuestMapping(handle) ||
            rt::queueLastRelease(handle,objects.at(handle)))
            throw std::runtime_error("Mapped final release bypassed worker");
        rt::runOnRenderThread([&]{releaseGuest(handle);});
        // Recreate exactly the same view at the same guest address.
        const auto resume=next;
        next=handle;
        const auto recycled=publishSurface(backendMip(texture.get(),0,0));
        next=resume;
        if (recycled!=handle || objects.at(handle).serial==serial ||
            uint32_t(fo2_unmap_surface(handle))!=uint32_t(D3DERR_INVALIDCALL) ||
            fo2_map_surface(handle,out,0,0)!=0 || fo2_unmap_surface(handle)!=0 ||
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

// Memory-check only. Submit two lifetimes at one guest address with no
// intermediate drain. Stop must join the decoders before the heap disappears.
static void stressGuestUploads(const fo2render::PixelTarget& target,unsigned round) {
    constexpr uint32_t batch=1024;
    static uint32_t guest[batch*18+16],next,live;
    next=16;live=0;
    guestBase=guest;
    allocateGuest=[](uint32_t bytes){
        const auto address=next;
        next+=bytes;
        if(next>sizeof guest)throw std::runtime_error("Stress guest heap exceeded");
        ++live;
        return address;
    };
    freeGuest=[](uint32_t address){
        write(address,0xdeadbeef);
        --live;
    };
    struct Restore {
        ~Restore(){rt::stop();guestBase=nullptr;allocateGuest=nullptr;freeGuest=nullptr;}
    } restore;
    const auto out=allocateGuest(8);
    const auto slot=next;
    const auto start=rt::head.load();
    const auto pins=rt::resourceStats.pinnedMips;
    auto texture=std::static_pointer_cast<BackendTexture>(target.storage);
    std::weak_ptr<CompressedTexture> shadow;
    uint64_t previous=0;
    uint8_t expected[64]{};
    for (unsigned pass=0;pass<2;++pass) {
        const auto resume=next;
        next=slot;
        const auto handle=publishTexture(texture);
        if (pass) next=resume;
        auto& object=objects.at(handle);
        if (handle!=slot || object.serial==previous)
            throw std::runtime_error("Stress texture address or generation mismatch");
        previous=object.serial;
        const bool compressed=(pass+round)%2;
        if (compressed) {
            object.compressed.texture=std::make_shared<CompressedTexture>(D3DFMT_DXT1,4,4,1,1);
            shadow=object.compressed.texture;
        }
        for (unsigned i=0;i<batch;++i) {
            if (!rt::beginMipWrite(handle,0,out,0,D3DLOCK_DISCARD))
                throw std::runtime_error("Stress test requires asynchronous texture writes");
            auto* bytes=static_cast<uint8_t*>(pointer(guest[out/4+1]));
            if (compressed) {
                const uint16_t color=uint16_t(1+round*batch+i);
                std::memset(bytes,0,8);
                std::memcpy(bytes,&color,2);
                if (i+1==batch) {
                    auto rgba=decodeDXT(1,4,4,bytes,8);
                    std::memcpy(expected,rgba.data(),sizeof expected);
                }
            } else {
                for (unsigned j=0;j<64;++j) bytes[j]=uint8_t(i+j+round);
                if (i+1==batch) std::memcpy(expected,bytes,sizeof expected);
            }
            if (!rt::endMipWrite(handle,0))
                throw std::runtime_error("Stress mip commit failed");
        }
        if (!rt::queueLastRelease(handle,object))
            throw std::runtime_error("Stress texture did not retire into FIFO");
    }
    freeGuest(out);
    rt::stop();
    uint8_t actual[64]{};
    if (rt::head.load()>=start || rt::head.load()!=rt::tail.load() ||
        rt::resourceStats.pinnedMips-pins!=2*batch || rt::pendingMipBytes ||
        !rt::pendingMips.empty() || !rt::texLocks.empty() || !objects.empty() ||
        live || !shadow.expired() || !target.read(actual,sizeof actual,16) ||
        std::memcmp(actual,expected,sizeof actual))
        throw std::runtime_error("Stress FIFO wrap, ownership or final pixels failed");
}

// Exercise actual FIFO ownership with a CPU-backed 4x4 RGBA level. Expected
// failures run inside a sync slot so the normal fatal stop policy stays intact.
void fo2CheckPixelOrderingCPU(fo2render::PixelTarget target) {
    if (rt::running || rt::queue || rt::enabled || guestBase || !objects.empty() || !resourceLocks.empty())
        throw std::runtime_error("Expected idle guest and render FIFO");
    std::weak_ptr<fo2render::PixelStorage> owner=target.storage;
    uint8_t bytes[64]={},out[64]={};
    const fo2render::PixelUpload pixels{bytes,sizeof bytes,16,4,16};
    const auto* setting=std::getenv("FO2_RESOURCE_STRESS");
    const bool stress=setting && !std::strcmp(setting,"1");
    const unsigned rounds=stress ? 32 : 2;
    for (unsigned round=0;round<rounds;++round) {
        if (stress) rt::head=rt::tail=UINT32_MAX-1535;
        rt::start();
        struct Stop { ~Stop(){rt::stop();} } stop;
        checkGuestSurfaceOrdering(target,round%2);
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
                try { rt::consumer.exec(cmd); }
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
        auto image=backendImage(static_cast<BackendTexture*>(target.storage.get()));
        const auto version=image->version;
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
        if (stress) stressGuestUploads(target,round);
        else rt::stop();
        if (image->version!=version+128+(stress ? 2048 : 0))
            throw std::runtime_error("Missing or repeated texture uploads");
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
    if (stress) std::printf("[Metal check] Resource stress passed rounds=%u FIFO=%u pinned=%u wraps=%u\n",
                            rounds,rt::queueSize,rounds*2048,rounds);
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
    rt::consumer.exec(upload);
    if(!lifetime.expired())throw std::runtime_error("DXT shadow retained after upload");
}
bool fo2QueueMaterialBatch(fo2guest::GroupContext,const fo2scene::MaterialBatch&,const fo2guest::DriverPalette*);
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
    // Native writes can precede any legacy device method, as in player startup.
    if (!rt::rememberDevice(handle)) throw std::runtime_error("Missing fixture frame context");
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
            rt::consumer.exec(rt::queue[i]);rt::tail=i+1;
        }
    };
    const auto out=allocateGuest(4);
    // Device references used to bypass the common reference path.
    if (call(2,1,handle)!=2 || call(2,2,handle)!=1 || rt::head!=rt::tail)
        throw std::runtime_error("Device reference changed the command stream");
#ifdef FO2_D3DX_LIFTED
    {
        uint32_t args[10]={handle},words=0;
        if (finishGuestGraphics(methodBase+2*4096+82*16,args,&words)!=uint32_t(D3DERR_INVALIDCALL) ||
            words!=7 || rt::head!=rt::tail)
            throw std::runtime_error("Rejected draw retried or lost stack cleanup");
    }
#endif
    DWORD previous=0;
    if (!backendReadState(dynamic_cast<fo2render::CommandContext*>(device),{fo2render::StateField::Raster,0,D3DRS_CULLMODE},&previous))
        throw std::runtime_error("Initial cull state unavailable");
    fo2_set_raster(FO2_RASTER_CULL,D3DCULL_NONE);
    call(2,60,handle);
    if(call(2,60,handle)!=uint32_t(D3DERR_INVALIDCALL))
        throw std::runtime_error("Nested state block accepted");
    fo2_set_raster(FO2_RASTER_CULL,D3DCULL_NONE);
    fo2render::submitSampler(0,FO2_SAMPLER_ADDRESS_U,D3DTADDRESS_CLAMP);
    call(2,58,handle,D3DRS_CULLMODE,out);
    if(guest[out/4]!=D3DCULL_NONE || rt::head!=4)
        throw std::runtime_error("Recording skipped a masked setter or lost active state");
    call(2,61,handle,out);
    const auto block=guest[out/4];
    if (objects.at(block).fixture || !objects.at(block).snapshot || !objects.at(block).owner)
        throw std::runtime_error("State block did not retain its native snapshot");
    fo2_set_raster(FO2_RASTER_CULL,D3DCULL_CW);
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
        fo2_set_raster(FO2_RASTER_CULL,D3DCULL_NONE);
        fo2_set_float_constants(FO2_CONSTANT_PIXEL,1,1,pointer(data));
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
        fo2_set_raster(FO2_RASTER_CULL,D3DCULL_CW);
        std::memset(pointer(data),0,sizeof row);
        fo2_set_float_constants(FO2_CONSTANT_PIXEL,1,1,pointer(data));
        consume();
        // The next state must observe the material writes first. Reuse
        // producer scratch before consuming either queued command.
        auto* context=dynamic_cast<fo2render::CommandContext*>(device);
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
    // The test drives the FIFO manually. Drain before any ordered read.
    for (uint32_t width:{0u,2u,4u}) {
        const auto mapped=allocateGuest(4);
        const bool index=width!=0;
        if (fo2_create_geometry(out,32,width,D3DUSAGE_DYNAMIC))
            throw std::runtime_error("Native geometry creation failed");
        const auto key=guest[out/4];
        std::weak_ptr<void> owner=objects.at(key).owner;
        if (!key || guest[key/4] || objects.at(key).descriptor ||
            !fo2_map_geometry(key,30,4,mapped,0) || !fo2_unmap_geometry(key) ||
            !fo2_map_geometry(key,0,4,mapped,D3DLOCK_READONLY|D3DLOCK_DISCARD) ||
            fo2_map_geometry(key,4,4,mapped,D3DLOCK_DISCARD) ||
            !fo2_map_geometry(key,8,4,mapped,0))
            throw std::runtime_error("Opaque geometry key or map validation failed");
        write(guest[mapped/4],0x12345678);
        if (fo2_unmap_geometry(key) || !fo2_unmap_geometry(key))
            throw std::runtime_error("Geometry upload ownership mismatch");
        consume();
        if (fo2_map_geometry(key,4,0,mapped,D3DLOCK_READONLY) ||
            guest[guest[mapped/4]/4]!=0x12345678 || fo2_unmap_geometry(key) ||
            fo2_map_geometry(key,8,4,mapped,D3DLOCK_DISCARD))
            throw std::runtime_error("Geometry readback or discard failed");
        write(guest[mapped/4],0xabcdef01);
        if (fo2_unmap_geometry(key) || !fo2_bind_geometry(!index,key,8) ||
            fo2_bind_geometry(index,key,8))
            throw std::runtime_error("Geometry kind check failed");
        const auto before=rt::head.load();
        if (fo2_bind_geometry(index,key,8) || before!=rt::head)
            throw std::runtime_error("Repeated geometry bind was queued");
        if (!rt::asyncBuffersOn()) consume();
        rt::enabled=rt::asyncBuffersOn();
        const auto remaining=fo2_release_geometry(key);
        rt::enabled=false;
        if (remaining || owner.expired() || rt::cachedObject(key) || rt::bufferShadows.count(key))
            throw std::runtime_error("Final geometry release lost its live binding");
        consume();
        auto& bindings=rt::shadow->buffers;
        auto* storage=index ? bindings.indices.get() : bindings.streams[0].storage.get();
        uint32_t data[3]{};
        if (!storage || storage->indexBytes!=width || !storage->readRange(0,data,sizeof data) ||
            data[1] || data[2]!=0xabcdef01 || fo2_bind_geometry(index,0,0))
            throw std::runtime_error("Retired geometry lost its final upload");
        consume();
        if (!owner.expired()) throw std::runtime_error("Geometry retained after unbind");
    }
    std::puts("[Metal check] Opaque vertex/index keys, discard, rebinding and FIFO retirement passed");
    {
        // Reissue the fixture's last two guest words while the old storage
        // is still bound. No other guest allocations occur in this interval.
        std::weak_ptr<void> oldVertices,oldIndices;
        const auto first=next;
        for (unsigned pass=0;pass<2;++pass) {
            if (fo2_create_geometry(out,32,0,0) || guest[out/4]!=first ||
                fo2_create_geometry(out,32,2,0) || guest[out/4]!=first+4 ||
                next!=first+8 || fo2_bind_geometry(0,first,16) || fo2_bind_geometry(1,first+4,0))
                throw std::runtime_error("Geometry reset fixture did not reuse keys");
            std::weak_ptr<void> vertices=objects.at(first).owner,indices=objects.at(first+4).owner;
            if (!rt::asyncBuffersOn()) consume();
            rt::enabled=rt::asyncBuffersOn();
            const auto v=fo2_release_geometry(first),i=fo2_release_geometry(first+4);
            rt::enabled=false;
            if (v || i || vertices.expired() || indices.expired() || next!=first+8)
                throw std::runtime_error("Geometry lost before reset");
            if (!pass) {
                oldVertices=vertices;
                oldIndices=indices;
                next=first;
                continue;
            }
            consume();
            if (!oldVertices.expired() || !oldIndices.expired() ||
                rt::shadow->buffers.streams[0].storage!=vertices.lock() ||
                rt::shadow->buffers.indices!=indices.lock())
                throw std::runtime_error("Reused keys kept previous storage");
            if (!fo2_unbind_geometry()) throw std::runtime_error("Geometry reset missing context");
            const auto after=rt::head.load();
            auto& bindings=rt::shadow->buffers;
            if (!fo2_unbind_geometry() || after!=rt::head || bindings.streams[0].storage ||
                bindings.streams[0].stride || bindings.streams[0].offset || bindings.indices)
                throw std::runtime_error("Geometry reset left stale or redundant bindings");
            consume();
            if (!vertices.expired() || !indices.expired())
                throw std::runtime_error("Reset retained geometry after FIFO drain");
        }
        std::puts("[Metal check] Geometry key reuse and ordered reset passed");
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
        const auto context=fo2GroupContext();
        const bool ok=fo2GroupBindings(context,0,2,textures,w) && w &&
            !fo2GroupBindings(context,vb,0,textures,w) && !fo2GroupBindings(context,0,1,textures,w) &&
            fo2GroupBuffer(vb,false,60,4) && !fo2GroupBuffer(vb,false,61,4) &&
            !fo2GroupBuffer(vb,true,0,0) && !fo2QueueBufferBinding(context,true,vb,0) &&
            !fo2guest::acceptsRange(batch,32,w) && !fo2QueueMaterialBatch(context,batch,nullptr);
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
            auto bind=[&](uint32_t resource) -> uint32_t {
                if (method!=86) return call(2,method+1,handle,resource);
                fo2_set_declaration(resource);
                return 0;
            };
            if (!storage || bind(original))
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
            if (object.fixture) throw std::runtime_error("Unexpected pipeline wrapper");
            if (method==86) size/=sizeof(D3DVERTEXELEMENT9);
            auto hr=fo2guest::program::queryProgram(object.pipeline,pointer(input),&size);
            if (method==86) size*=sizeof(D3DVERTEXELEMENT9);
            if (FAILED(hr) || size!=bytes || std::memcmp(pointer(input),source,bytes))
                throw std::runtime_error("Pipeline readback changed original bytes");
            const auto before=rt::filtered;
            if (bind(restored) || rt::filtered!=before+1)
                throw std::runtime_error("Recreated pipeline interface forced a redundant bind");
            if (method==86) {
                // A fixed layout clears the declaration even if its old wrapper is still live.
                call(2,89,handle,D3DFVF_XYZ);
                consume();
                if (call(2,88,handle,out) || guest[out/4] ||
                    call(2,90,handle,out) || guest[out/4]!=D3DFVF_XYZ)
                    throw std::runtime_error("Fixed vertex format kept a stale declaration");
                fo2_set_declaration(restored);
                consume();
                if (call(2,90,handle,out) || guest[out/4])
                    throw std::runtime_error("Restored declaration kept a stale fixed format");
            }
            rt::forgetShadow();
            if (call(2,method+2,handle,out) || guest[out/4]!=restored || object.references!=3)
                throw std::runtime_error("Uncached pipeline query changed the live interface");
            object.references-=3;
            rt::retireQueued(restored);
            bind(0);
            consume();
            if (call(2,method+2,handle,out) || guest[out/4])
                throw std::runtime_error("Stale pipeline binding after unbind");
        };
        // Record a layout, retire its guest key before consumption and
        // allocate a different layout at that address before replay.
        const auto input=allocateGuest(sizeof elements+4);
        std::memcpy(pointer(input+1),elements,sizeof elements);
        const auto key=fo2_create_declaration(input+1);
        if (!key || guest[key/4] || objects.at(key).descriptor || objects.at(key).fixture ||
            fo2_create_declaration(0))
            throw std::runtime_error("Invalid native declaration key");
        std::weak_ptr<void> original=objects.at(key).owner;
        fo2_set_declaration(key);
        call(2,60,handle);
        fo2_set_declaration(key);
        call(2,61,handle,out);
        const auto recordedLayout=guest[out/4];
        rt::enabled=true;
        const auto remaining=fo2_release_declaration(key);
        rt::enabled=false;
        if (remaining || rt::cachedObject(key) || original.expired())
            throw std::runtime_error("Queued declaration retired too early");
        const auto savedNext=next;
        next=key;
        std::memcpy(pointer(input+1),elements+1,sizeof elements-sizeof elements[0]);
        const auto replacement=fo2_create_declaration(input+1);
        next=savedNext;
        if (replacement!=key || objects.at(replacement).owner==original.lock())
            throw std::runtime_error("Declaration key reuse failed");
        std::weak_ptr<void> current=objects.at(replacement).owner;
        auto checkLayout=[&](const std::weak_ptr<void>& expected,const D3DVERTEXELEMENT9* data,UINT count) {
            consume();
            BackendBinding live;
            D3DVERTEXELEMENT9 copied[3]{};
            UINT size=3;
            if (!backendReadBinding(rt::commandContext,{fo2render::StateField::Declaration},live) ||
                !live.pipeline || live.pipeline!=expected.lock() ||
                FAILED(fo2guest::program::queryProgram(live.pipeline.get(),copied,&size)) || size!=count ||
                std::memcmp(data,copied,count*sizeof copied[0]))
                throw std::runtime_error("Declaration storage changed during replay");
        };
        fo2_set_declaration(replacement);
        checkLayout(current,elements+1,2);
        call(11,5,recordedLayout);
        call(11,2,recordedLayout);
        checkLayout(original,elements,3);
        fo2_set_declaration(replacement);
        checkLayout(current,elements+1,2);
        if (!original.expired() || fo2_release_declaration(replacement) || current.expired())
            throw std::runtime_error("Declaration replay lifetime mismatch");
        fo2_unbind_geometry();
        fo2_set_declaration(0);
        consume();
        if (!current.expired()) throw std::runtime_error("Reset retained the active declaration");
        std::puts("[Metal check] Opaque declaration reuse, recording, replay and reset passed");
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
        using Field=fo2render::StateField;
        auto bindTexture=[](uint32_t slot,BackendTexture* resource) {
            if (!rt::submitBinding({Field::Texture,slot,0,0,resource},0,rt::commandContext,true))
                throw std::runtime_error("Native material texture submission failed");
        };
        call(2,60,handle);
        bindTexture(15,selected.get());
        call(2,61,handle,out);
        const auto saved=guest[out/4];
        --object.references;
        rt::retireQueued(texture);
        consume();
        if (shadow.expired() || call(2,64,handle,15,out) || guest[out/4])
            throw std::runtime_error("Recording changed live texture or lost DXT data");
        const bool grouped=cube && rt::compactMaterials;
        if (grouped) rt::beginGroup(rt::commandContext);
        bindTexture(14,selected.get());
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
        bindTexture(14,objects.at(guest[out/4]).texture);
        if (rt::filtered!=textureFiltered+1)
            throw std::runtime_error("Readback repeated a native texture bind");
        releaseGuest(guest[out/4]);
        bindTexture(14,nullptr);
        call(11,5,saved);
        call(11,2,saved);
        consume();
        if (call(2,64,handle,15,out) || !guest[out/4])
            throw std::runtime_error("Missing restored texture");
        const auto restored=guest[out/4];
        auto& bound=objects.at(restored);
        if (bound.fixture) throw std::runtime_error("Unexpected texture wrapper");
        auto* view=backendAcquireTexture(pinStorage(bound.texture));
        if (bound.kind!=(cube ? Kind::Cube : Kind::Texture) || bound.texture!=storage ||
            !bound.compressed.texture || bound.compressed.texture->bytes(face,1)[0]!=73 ||
            view->GetLOD()!=1 || view->GetAutoGenFilterType()!=D3DTEXF_POINT ||
            call(2,64,handle,15,out) || guest[out/4]!=restored || bound.references!=2)
            throw std::runtime_error("Texture slot identity, settings or compressed mip lost");
        view->release();
        bound.references-=2;
        rt::retireQueued(restored);
        bindTexture(15,nullptr);
        consume();
        if (!shadow.expired() || call(2,64,handle,15,out) || guest[out/4])
            throw std::runtime_error("Unbound texture retained storage");
    }
    std::puts("[Metal check] FIFO 2D and cube slots restored DXT, mip settings and identity after release");
    // Exercise the player path without constructing a compatibility texture.
    // The guest can retain a single face/mip beyond its last parent reference.
    // Exercise the same opaque keys and map/unmap calls as the two game loaders.
    for (uint32_t faces:{1u,6u}) {
        const auto face=faces-1;
        if (fo2_create_image(out,8,8,2,faces,0,D3DFMT_DXT1,D3DPOOL_MANAGED))
            throw std::runtime_error("Game image allocation failed");
        const auto parent=guest[out/4],mapped=allocateGuest(8);
        std::weak_ptr<void> owner=objects.at(parent).owner;
        if (guest[parent/4] || objects.at(parent).descriptor ||
            fo2_image_levels(parent)!=2 || fo2_image_extent(parent,1)!=((uint64_t(4)<<32)|4) ||
            fo2_image_extent(parent,2) || !fo2_map_image(parent,faces,1,mapped,0,0) ||
            !fo2_map_image(parent,face,2,mapped,0,0) || !fo2_unmap_image(parent,face,1))
            throw std::runtime_error("Invalid opaque key or mip bounds");
        if (fo2_map_image(parent,face,1,mapped,0,D3DLOCK_DISCARD) || guest[mapped/4]!=8 ||
            !fo2_map_image(parent,face,1,mapped,0,0))
            throw std::runtime_error("Game level map or duplicate map check failed");
        const uint32_t blocks[]={0x07e0f800,0x55555555};
        std::memcpy(pointer(guest[mapped/4+1]),blocks,sizeof blocks);
        if (fo2_unmap_image(parent,face,1) || !fo2_unmap_image(parent,face,1))
            throw std::runtime_error("Game level unmap failed");
        consume();
        rt::reclaimMips();
        if (fo2_map_image(parent,face,1,mapped,0,D3DLOCK_READONLY) ||
            std::memcmp(pointer(guest[mapped/4+1]),blocks,sizeof blocks) || fo2_unmap_image(parent,face,1))
            throw std::runtime_error("Game level lost compressed bytes");
        uint32_t local[3]{};
        if (fo2_select_upload(parent,face,1,out,local))
            throw std::runtime_error("Game mip selection failed");
        if (local[0]) {
            if (guest[out/4] || local[0]!=parent || local[1]!=face || local[2]!=1 || objects.at(parent).children)
                throw std::runtime_error("Direct mip selection published a view");
            std::lock_guard<std::recursive_mutex> lock(objectsMutex);
            write(out,publishMipView(parent,objects.at(parent),face,1));
        }
        const auto child=guest[out/4];
        if (!child || fo2_select_upload(parent,face,1,out,local) || local[0] || guest[out/4]!=child ||
            fo2_release_image(parent) || owner.expired() || fo2_image_levels(parent) ||
            fo2_release_image(child)!=1 || fo2_release_image(child) || !owner.expired() ||
            objects.count(parent) || objects.count(child))
            throw std::runtime_error("Aliased mip lifetime mismatch");
    }
    std::puts("[Metal check] Opaque 2D and cube keys, map failures, DXT reads and child retirement passed");
    for (bool cube:{false,true}) {
        const uint32_t imageArgs[]={handle,8,8,2,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,out,0};
        const uint32_t cubeArgs[]={handle,8,2,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,out,0};
        if (createGuestImage(dynamic_cast<fo2render::CommandContext*>(device),cube ? cubeArgs : imageArgs,cube))
            throw std::runtime_error("Native image allocation failed");
        const auto parent=guest[out/4];
        auto& image=objects.at(parent);
        std::weak_ptr<void> owner=image.owner;
        const uint32_t face=cube ? 5 : 0;
        auto native=rt::textureImage(parent);
        if (!native || native->levels!=2 || rt::textureImage(0) ||
            rt::textureExtent(parent,0)!=((uint64_t(8)<<32)|8) ||
            rt::textureExtent(parent,1)!=((uint64_t(4)<<32)|4) ||
            rt::textureExtent(parent,2) || rt::textureExtent(parent,UINT32_MAX))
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
        if (cube) {
            const auto mapped=allocateGuest(8);
            if (fo2_map_image(parent,face,1,mapped,0,D3DLOCK_READONLY) || fo2CanUploadMip(mip) ||
                !fo2CanUploadMip({parent,0,1}) || fo2_unmap_image(parent,face,1) || !fo2CanUploadMip(mip))
                throw std::runtime_error("Cube lock escaped its face or survived unmap");
            freeGuest(mapped);
        }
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
        if (image.fixture || !image.texture || owner.expired() || query() || fo2CanUploadMip(mip))
            throw std::runtime_error("Native image view creation failed");
        const auto child=guest[out/4];
        auto& view=objects.at(child);
        if (view.fixture || !view.owner || view.pixels.face!=face || view.pixels.level!=1 ||
            view.pixels.storage!=image.pixels.storage || query() || guest[out/4]!=child ||
            view.references!=2 || image.children!=1)
            throw std::runtime_error("Mip alias or parent reference mismatch");
        const auto mapped=allocateGuest(8);
        if (mapGuestPixels(parent,image.kind,face,1,mapped,nullptr,D3DLOCK_DISCARD))
            throw std::runtime_error("Native image mapping failed");
        write(guest[mapped/4+1],0xff336699);
        if (finishPixels(parent,face*32+1) || fo2_release_image(parent) || owner.expired() ||
            fo2_map_surface(child,mapped,0,D3DLOCK_READONLY) ||
            !fo2_map_surface(child,mapped,0,D3DLOCK_READONLY) ||
            guest[guest[mapped/4+1]/4]!=0xff336699 || fo2_unmap_surface(child) ||
            !fo2_unmap_surface(child))
            throw std::runtime_error("Surface lost parent pixels after release");
        if (fo2_release_image(child)!=1 || fo2_release_image(child) || objects.count(parent) || objects.count(child))
            throw std::runtime_error("Retired mip still registered");
        // A read-only mapping can retain pixels until the periodic guest shadow sweep.
        rt::sweepSurfaceShadows();
        if (!owner.expired() || rt::surfaceShadows.count(child))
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
            const auto texture=publishTexture(backendAllocateTexture(dynamic_cast<fo2render::CommandContext*>(device),16,16,2,isCube ? 6 : 1,
                D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT));
            const auto serial=nextObjectSerial;
            const unsigned side=isCube ? 5 : 0;
            if (rt::bindMipTarget(texture,!isCube,0,0) || rt::bindMipTarget(texture,isCube,side+1,0) ||
                rt::bindMipTarget(texture,isCube,side,2) || !rt::bindMipTarget(texture,isCube,side,1) ||
                nextObjectSerial!=serial || objects.at(texture).children || !rt::viewportKnown ||
                rt::viewportShadow.width!=8 || rt::viewportShadow.height!=8)
                throw std::runtime_error("Invalid direct texture target or unexpected guest surface");
            std::weak_ptr<BackendSurface> view=rt::colorBinding.storage;
            releaseGuest(texture);
            rt::colorBinding={};
            consume();
            if (view.expired() || view.lock()->view->baseFace!=side || view.lock()->view->baseLevel!=1 ||
                backendAttachment(dynamic_cast<fo2render::CommandContext*>(device),false)!=view.lock())
                throw std::runtime_error("Direct target lost its image or mip in flight");
            backendApplyState(rt::commandContext,{fo2render::StateField::ColorTarget,0,0,0,backendSurface(back)});
            rt::targetPins[rt::arenaIndex].clear();
            if (!view.expired()) throw std::runtime_error("Retired direct target remained pinned");
        }
        std::puts("[Metal check] Direct 2D and cube targets survived texture retirement without guest surfaces");
        {
            auto makeColor=[&](unsigned size) {
                return publishTexture(backendAllocateTexture(dynamic_cast<fo2render::CommandContext*>(device),size,size,1,1,
                    D3DUSAGE_RENDERTARGET,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT));
            };
            const auto src=makeColor(8),dst=makeColor(4);
            const auto serial=nextObjectSerial;
            if (!rt::bindMipTarget(src,false,0,0))
                throw std::runtime_error("Missing post source");
            consume();
            backendClear(rt::commandContext,{0,D3DCLEAR_TARGET,0xff336699,1,0},nullptr);
            const auto pending=rt::head.load();
            const auto pins=rt::targetPins[rt::arenaIndex].size();
            if (fo2_copy_color_to_mip(0,4,4)!=FO2_COPY_INVALID ||
                fo2_copy_color_to_mip(src,8,8)!=FO2_COPY_READY ||
                fo2_copy_color_to_mip(dst,5,4)!=FO2_COPY_READY ||
                rt::head!=pending || rt::targetPins[rt::arenaIndex].size()!=pins)
                throw std::runtime_error("Rejected post copy retained or queued a view");
            const auto mapped=allocateGuest(8);
            for (bool known:{true,false}) {
                if (!known) rt::colorBinding={};
                if (fo2_copy_color_to_mip(dst,4,4)!=FO2_COPY_READY ||
                    rt::head!=pending+(known ? 1 : 2) ||
                    nextObjectSerial!=serial || objects.at(src).children || objects.at(dst).children)
                    throw std::runtime_error("Post copy lost ordering or published a descriptor");
                consume();
                if (lockTexture(dst,0,mapped,nullptr,D3DLOCK_READONLY))
                    throw std::runtime_error("Post copy readback failed");
                const auto pixels=guest[mapped/4+1],pitch=guest[mapped/4];
                if (guest[pixels/4]!=0xff336699 || guest[(pixels+3*pitch+12)/4]!=0xff336699 ||
                    finishPixels(dst,0))
                    throw std::runtime_error("Post copy scaled pixels mismatch");
            }
            if (fo2_copy_color_to_mip(dst,4,4)!=FO2_COPY_READY)
                throw std::runtime_error("Post copy unavailable before retirement");
            std::weak_ptr<BackendSurface> copied=rt::targetPins[rt::arenaIndex].back().depth;
            releaseGuest(src);
            releaseGuest(dst);
            if (copied.expired()) throw std::runtime_error("Post copy destination retired early");
            consume();
            backendApplyState(rt::commandContext,{fo2render::StateField::ColorTarget,0,0,0,backendSurface(back)});
            rt::targetPins[rt::arenaIndex].clear();
            if (!copied.expired()) throw std::runtime_error("Post copy destination remained pinned");
            std::puts("[Metal check] Direct color copies, ordered lookup, scaled pixels and retirement passed");
        }
        // A depth key may disappear before the bound target reaches the consumer.
        const auto formatOut=allocateGuest(4);
        if (!fo2_create_depth(out,formatOut,0,8,0) || guest[out/4] || guest[formatOut/4])
            throw std::runtime_error("Invalid depth extent published a key");
        for (const bool wide:{false,true}) {
            if (fo2_create_depth(out,formatOut,8,8,wide) ||
                guest[formatOut/4]!=(wide ? D3DFMT_D32 : D3DFMT_D16))
                throw std::runtime_error("Depth selection failed");
            const auto key=guest[out/4];
            const auto& entry=objects.at(key);
            auto* target=entry.surface;
            if (guest[key/4] || entry.descriptor || entry.fixture || !target || !target->view->depth ||
                target->view->stencil || target->view->width!=8 || target->view->height!=8)
                throw std::runtime_error("Depth key or storage mismatch");
            std::weak_ptr<void> owner=entry.owner;
            fo2_set_depth_attachment(key);
            if (!rt::asyncBuffersOn()) consume();
            rt::enabled=rt::asyncBuffersOn();
            const auto remaining=fo2_release_image(key);
            rt::enabled=false;
            if (remaining || rt::cachedObject(key) || owner.expired())
                throw std::runtime_error("Depth retirement lost queued storage");
            consume();
            if (backendAttachment(dynamic_cast<fo2render::CommandContext*>(device),true).get()!=target)
                throw std::runtime_error("Depth binding lost retired key");
            fo2_set_depth_attachment(0);
            consume();
            if (!owner.expired()) throw std::runtime_error("Unbound depth retained storage");
        }
        backendApplyState(rt::commandContext,{fo2render::StateField::DepthTarget,0,0,0,backendSurface(depth)});
        rt::depthBinding={pinStorage(backendSurface(depth)),true};
        std::puts("[Metal check] Opaque depth keys, format choice and queued retirement passed");
        auto colorHandle=wrap(face,Kind::Surface),depthHandle=wrap(temporary,Kind::Surface);
        auto* colorStorage=objects.at(colorHandle).surface;
        auto* depthStorage=objects.at(depthHandle).surface;
        std::weak_ptr<fo2render::Image> colorView=colorStorage->view,depthView=depthStorage->view;
        cube->release();
        // Drain explicitly so a synchronous read cannot hide stale producer state.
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
        fo2_set_viewport(1,2,4,3);
        verify({1,2,4,3,0.f,1.f});
        auto bindColor=[&] {
            auto* surface=objects.at(colorHandle).surface;
            rt::rememberColorTarget(pinStorage(surface));
            rt::publishState({fo2render::StateField::ColorTarget,0,0,0,surface},rt::commandContext);
        };
        for (bool direct:{false,true}) {
            auto send=[&](uint32_t method,uint32_t self,uint32_t x=0,uint32_t y=0) {
                uint32_t args[]={self,x,y};
                if (direct) {
                    rt::enabled=true;
                    const bool queued=fo2QueueBlock(method,args);
                    rt::enabled=false;
                    if (!queued) throw std::runtime_error("Unexpected direct viewport dispatch refusal");
                    return;
                }
                if (call(method<=5 ? 11 : 2,method,self,x,y))
                    throw std::runtime_error("Deferred viewport dispatch failed");
            };
            auto set=[&](const D3DVIEWPORT9& v) {
                fo2render::Viewport payload{v.X,v.Y,v.Width,v.Height,v.MinZ,v.MaxZ};
                fo2render::submitViewport(payload);
                payload={};
            };
            for (unsigned scope:{0u,D3DSBT_PIXELSTATE,D3DSBT_VERTEXSTATE,D3DSBT_ALL}) {
                set(a);
                verify(a);
                if (!scope) {
                    send(60,handle);
                    set(b);
                    verify(a);
                    bindColor();
                    verify(full);
                    send(61,handle,out);
                } else send(59,handle,scope,out);
                const auto block=guest[out/4];
                bindColor();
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
        bindColor();
        fo2_set_depth_attachment(depthHandle);
        if (!rt::viewportKnown || rt::viewportShadow.width!=8 || rt::viewportShadow.height!=8 ||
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
        fo2_set_depth_attachment(0);
        if (rt::restoreTargets()!=2 || rt::restoreTargets()!=0)
            throw std::runtime_error("Native attachments were not consumed once");
        fo2_set_depth_attachment(0);
        if (!rt::saveTargets() || rt::restoreTargets()!=1 || rt::depthBinding.storage ||
            nextObjectSerial!=published)
            throw std::runtime_error("Null depth was lost or a target handle was published");
        consume();
        // Both views are still pinned by the first pair.
        rt::depthBinding={pinStorage(depthStorage),true};
        backendApplyState(rt::commandContext,{fo2render::StateField::DepthTarget,0,0,0,depthStorage});
        rt::targetPins[rt::arenaIndex].clear();
        if (rt::asyncTargetsOn()) {
            for (const bool isDepth:{false,true}) {
                const auto status=isDepth ? call(2,40,handle,out) : call(2,38,handle,0,out);
                const auto h=guest[out/4];
                if (status || !h || objects.at(h).fixture || objects.at(h).surface!=(isDepth ? depthStorage : colorStorage) ||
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
        std::unique_ptr<GuestPixelMapping> pixels0;
        if (FAILED(backendMap(backendSurfacePixels(backendSurface(source)),&lock,nullptr,0,pixels0))) throw std::runtime_error("Transfer fixture lock failed");
        for (int y=0;y<4;y++) for (int x=0;x<6;x++) {
            const uint32_t color=0xff112200u+uint32_t(y*6+x);
            std::memcpy(static_cast<uint8_t*>(lock.pBits)+y*lock.Pitch+x*4,&color,4);
        }
        if (FAILED(pixels0->finish())) throw std::runtime_error("Fixture unmap failed");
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
        std::unique_ptr<GuestPixelMapping> pixels1;
        if (FAILED(backendMap(backendSurfacePixels(backendSurface(stage)),&lock,nullptr,D3DLOCK_READONLY,pixels1)))
            throw std::runtime_error("Transfer fixture read failed");
        for (int y=0;y<8;y++) for (int x=0;x<8;x++) {
            uint32_t actual;
            std::memcpy(&actual,static_cast<uint8_t*>(lock.pBits)+y*lock.Pitch+x*4,4);
            const uint32_t expected=x>=2 && x<6 && y>=2 && y<6 ?
                0xff112200u+uint32_t((1+(y-2)/2)*6+2+(x-2)/2) : 0;
            if (actual!=expected) throw std::runtime_error("Queued mip upload/copy/blit/readback pixel mismatch");
        }
        if (FAILED(pixels1->finish())) throw std::runtime_error("Fixture unmap failed");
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
        // Use independent keys for legacy reads and overwrite an unaligned
        // source before FIFO consumption, as happens with the overlay stack.
        struct MatrixCase { Fo2TransformSlot slot; uint32_t key; };
        constexpr MatrixCase slots[]={{FO2_MATRIX_WORLD,256},{FO2_MATRIX_VIEW,2},
            {FO2_MATRIX_PROJECTION,3},{FO2_MATRIX_TEXTURE0,16},{FO2_MATRIX_TEXTURE1,17}};
        auto writeMatrices=[&](float base) {
            for (auto entry:slots) {
                auto value=transform;
                value.m[1][3]=base+entry.key;
                std::memcpy(pointer(input+1),&value,sizeof value);
                fo2_set_transform(entry.slot,pointer(input+1));
                std::memset(pointer(input+1),0,sizeof value);
            }
        };
        auto verifyMatrices=[&](float base) {
            consume();
            for (auto entry:slots) {
                auto expected=transform;
                expected.m[1][3]=base+entry.key;
                if (call(2,45,handle,entry.key,input) || std::memcmp(pointer(input),&expected,sizeof expected))
                    throw std::runtime_error("Transform slot or recording mismatch");
            }
        };
        auto writeRows=[&](float base) {
            for (auto stage:{FO2_CONSTANT_VERTEX,FO2_CONSTANT_PIXEL}) {
                float rows[8]={base,float(stage),2,3,4,5,6,7};
                std::memcpy(pointer(input+1),rows,sizeof rows);
                fo2_set_float_constants(stage,stage==FO2_CONSTANT_VERTEX ? 254 : 30,2,pointer(input+1));
                std::memset(pointer(input+1),0,sizeof rows);
            }
        };
        auto verifyRows=[&](float base) {
            consume();
            rt::forgetShadow();
            for (auto stage:{FO2_CONSTANT_VERTEX,FO2_CONSTANT_PIXEL}) {
                const bool vertex=stage==FO2_CONSTANT_VERTEX;
                const float expected[8]={base,float(stage),2,3,4,5,6,7};
                if (call(2,vertex ? 95 : 110,handle,vertex ? 254 : 30,input,2) ||
                    std::memcmp(pointer(input),expected,sizeof expected))
                    throw std::runtime_error("Native float constant readback mismatch");
            }
        };
        for (auto stage:{FO2_CONSTANT_VERTEX,FO2_CONSTANT_PIXEL}) {
            const unsigned limit=stage==FO2_CONSTANT_VERTEX ? 256 : 32;
            auto reject=[&](unsigned first,unsigned count,const void* src) {
                try { fo2_set_float_constants(stage,first,count,src); }
                catch (const std::runtime_error&) { return; }
                throw std::runtime_error("Invalid constant range accepted");
            };
            reject(0,0,&transform);
            reject(0,1,nullptr);
            reject(limit,1,&transform);
            reject(limit-1,2,&transform);
            reject(1,UINT32_MAX,&transform);
            reject(UINT32_MAX,1,&transform);
        }
        writeRows(10);
        verifyRows(10);
        call(2,60,handle);
        writeRows(20);
        call(2,61,handle,out);
        const auto rowBlock=guest[out/4];
        verifyRows(10);
        call(11,5,rowBlock);
        call(11,2,rowBlock);
        verifyRows(20);
        std::puts("[Metal check] Native VS/PS constants, range checks, unaligned copy and recording passed");
        writeMatrices(10);
        verifyMatrices(10);
        call(2,60,handle);
        writeMatrices(20);
        call(2,61,handle,out);
        const auto matrices=guest[out/4];
        verifyMatrices(10);
        call(11,5,matrices);
        call(11,2,matrices);
        verifyMatrices(20);
        fo2_set_transform(FO2_MATRIX_WORLD,&transform);
        if (!rt::queueTransform(rt::commandContext,D3DTS_WORLD,
                fo2render::readPayload<fo2render::TransformMatrix>(&scale),true))
            throw std::runtime_error("Native matrix multiply rejected");
        auto payload=fo2render::readPayload<fo2render::SurfaceMaterial>(&material);
        fo2render::submitSurfaceMaterial(payload);
        payload={};
        fo2render::Scissor rects[]={{-2,1,3,4},{13,14,20,20}};
        const auto before=rt::head.load();
        rt::enabled=true;
        deviceResetPending=true;
        const auto reset=fo2render::submitFramePresent();
        deviceResetPending=false;
        if (reset!=(fo2render::hostWindow() ? FO2_FRAME_RESET : FO2_FRAME_UNAVAILABLE) || rt::head!=before)
            throw std::runtime_error("Pending reset submitted a frame");
        if (!fo2render::hostWindow() && (fo2render::submitFramePresent()!=FO2_FRAME_UNAVAILABLE || rt::head!=before))
            throw std::runtime_error("Missing window submitted a frame");
        fo2render::submitFrameClear({0,D3DCLEAR_TARGET,0xff000000,1,0});
        rt::enabled=false;
        if (!rt::queueClear(rt::commandContext,{2,D3DCLEAR_TARGET,0xffff0000,1,0},rects))
            throw std::runtime_error("Partial clear submission failed");
        rects[0]=rects[1]={};
        std::memset(pointer(input),0,sizeof material);
        consume();
        transform.m[0][0]=2;
        transform.m[3][0]=6;
        if (call(2,45,handle,D3DTS_WORLD,input) || std::memcmp(pointer(input),&transform,sizeof transform) ||
            call(2,50,handle,input) || std::memcmp(pointer(input),&material,sizeof material))
            throw std::runtime_error("Queued transform or material round trip failed");
        std::puts("[Metal check] Five native transform slots, unaligned copy, recording and multiplication passed");
        call(2,60,handle);
        fo2_reset_surface_material();
        call(2,61,handle,out);
        const auto defaults=guest[out/4];
        consume();
        if (call(2,50,handle,input) || std::memcmp(pointer(input),&material,sizeof material))
            throw std::runtime_error("Recorded material changed live state");
        call(11,5,defaults);
        call(11,2,defaults);
        consume();
        D3DMATERIAL9 white{};
        white.Diffuse=white.Ambient={1.f,1.f,1.f,1.f};
        if (call(2,50,handle,input) || std::memcmp(pointer(input),&white,sizeof white))
            throw std::runtime_error("Native surface material defaults mismatch");
        std::puts("[Metal check] Native viewport and surface material payloads and replay passed");
        SurfaceHandle *source=nullptr,*stage=nullptr;
        if (FAILED(device->GetRenderTarget(0,&source)) ||
            FAILED(device->CreateOffscreenPlainSurface(16,16,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&stage,nullptr)) ||
            FAILED(device->GetRenderTargetData(source,stage)))
            throw std::runtime_error("Clear fixture readback failed");
        D3DLOCKED_RECT lock{};
        std::unique_ptr<GuestPixelMapping> pixels2;
        if (FAILED(backendMap(backendSurfacePixels(backendSurface(stage)),&lock,nullptr,D3DLOCK_READONLY,pixels2)))
            throw std::runtime_error("Clear fixture lock failed");
        for (int y=0;y<16;y++) for (int x=0;x<16;x++) {
            uint32_t actual;
            std::memcpy(&actual,static_cast<uint8_t*>(lock.pBits)+y*lock.Pitch+x*4,4);
            const bool red=(x<3 && y>=1 && y<4) || (x>=13 && y>=14);
            if (actual!=(red ? 0xffff0000u : 0xff000000u))
                throw std::runtime_error("Queued clipped clear mismatch");
        }
        if (FAILED(pixels2->finish())) throw std::runtime_error("Fixture unmap failed");
        std::vector<uint8_t> bmp;
        const fo2guest::BitmapRect crop{1,1,4,5};
        if (FAILED(encodeGameBitmap(backendSurface(stage),&crop,bmp)) || bmp.size()!=54+4*3*4 ||
            bmp[56]!=0 || bmp[54+3*12+2]!=255 || bmp[54+3*12+10]!=0)
            throw std::runtime_error("Cropped guest screenshot mismatch");
        if (FAILED(captureGameFrame(dynamic_cast<fo2render::CommandContext*>(device),backendSurface(stage))) || FAILED(encodeGameBitmap(backendSurface(stage),nullptr,bmp)) ||
            bmp.size()!=54+16*16*4)
            throw std::runtime_error("Full guest screenshot readback failed");
        const auto plain=publishSurface(backendPlainSurface(dynamic_cast<fo2render::CommandContext*>(device),2,2,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM));
        const auto mapped=allocateGuest(8);
        if (!plain || fo2_map_surface(plain,mapped,0,0) || guest[mapped/4]<8 ||
            !fo2_map_surface(plain,mapped,0,0))
            throw std::runtime_error("Plain surface map failed");
        write(guest[mapped/4+1],0xff336699);
        if (fo2_unmap_surface(plain) || !fo2_unmap_surface(plain) ||
            fo2_map_surface(plain,mapped,0,D3DLOCK_READONLY) || guest[guest[mapped/4+1]/4]!=0xff336699 ||
            fo2_unmap_surface(plain) || fo2_release_image(plain) || !fo2_map_surface(plain,mapped,0,0))
            throw std::runtime_error("Plain surface readback or retirement failed");
        const auto beforeCapture=objects.size();
        const auto full=bmp;
        const fo2guest::BitmapRect outside{0,0,17,16};
        if (guestFrameBitmap(nullptr,bmp) || bmp!=full ||
            guestFrameBitmap(&crop,bmp) || bmp.size()!=54+4*3*4 ||
            bmp[56]!=0 || bmp[54+3*12+2]!=255 || bmp[54+3*12+10]!=0 ||
            !guestFrameBitmap(&outside,bmp) || objects.size()!=beforeCapture)
            throw std::runtime_error("Frame snapshot or crop mismatch");
        std::puts("[Metal check] Native full and cropped guest BMP readback passed");
        stage->release();
        source->release();
        std::puts("[Metal check] Native transforms, material and two clipped clears passed (256 pixels)");
    }
    {
        struct Sample { Fo2SamplerProperty property; uint32_t key,value,saved; };
        Sample cases[]={
            {FO2_SAMPLER_ADDRESS_U,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP,0},
            {FO2_SAMPLER_ADDRESS_V,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP,0},
            {FO2_SAMPLER_ADDRESS_W,D3DSAMP_ADDRESSW,D3DTADDRESS_CLAMP,0},
            {FO2_SAMPLER_MAG,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR,0},
            {FO2_SAMPLER_MIN,D3DSAMP_MINFILTER,D3DTEXF_LINEAR,0},
            {FO2_SAMPLER_MIP,D3DSAMP_MIPFILTER,D3DTEXF_POINT,0},
            {FO2_SAMPLER_MAX_ANISOTROPY,D3DSAMP_MAXANISOTROPY,8,0}
        };
        constexpr uint32_t slot=1;
        auto read=[&](uint32_t key,uint32_t expected){
            if (call(2,68,handle,slot,key,out) || guest[out/4]!=expected)
                throw std::runtime_error("Native sampler shadow mismatch");
        };
        consume();
        for (auto& sample:cases) {
            if (!backendReadState(rt::commandContext,{fo2render::StateField::Sampler,slot,sample.key},&sample.saved))
                throw std::runtime_error("Sampler state unavailable");
            fo2_set_sampler(slot,sample.property,sample.value);
            read(sample.key,sample.value);
            const auto before=rt::filtered;
            fo2_set_sampler(slot,sample.property,sample.value);
            if (rt::filtered!=before+1) throw std::runtime_error("Repeated sampler write queued");
        }
        consume();
        rt::materialScope.begin(nullptr,2);
        fo2_set_sampler(slot,FO2_SAMPLER_ADDRESS_U,D3DTADDRESS_WRAP);
        read(D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP);
        rt::materialScope.end(nullptr);
        read(D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);
        consume();
        for (const auto& sample:cases) {
            uint32_t live=0;
            if (!backendReadState(rt::commandContext,{fo2render::StateField::Sampler,slot,sample.key},&live)
                || live!=sample.value) throw std::runtime_error("Native sampler backend mismatch");
            fo2_set_sampler(slot,sample.property,sample.saved);
        }
        consume();
        std::puts("[Metal check] Seven native sampler properties, duplicate filtering and material isolation passed");
    }
    {
        using F=fo2render::StateField;
        constexpr uint32_t keys[]={D3DTSS_TEXCOORDINDEX,D3DTSS_COLOROP,D3DTSS_COLORARG1,
            D3DTSS_COLORARG2,D3DTSS_ALPHAOP,D3DTSS_ALPHAARG1,D3DTSS_ALPHAARG2};
        // Independent expected values from the lifted initialization at 005A677A.
        constexpr uint32_t values[][7]={{0,4,2,0,4,2,0},{1,1,2,1,1,2,1},
                                        {2,1,2,1,1,2,1},{3,1,2,1,1,2,1}};
        uint32_t saved[4][7]{};
        auto checkStages=[&](bool reset) {
            for (unsigned slot=0;slot<4;++slot) for (unsigned k=0;k<7;++k) {
                uint32_t actual=0;
                if (!backendReadState(rt::commandContext,{F::TextureStage,slot,keys[k]},&actual)
                    || actual!=(reset ? values[slot][k] : 3u+slot))
                    throw std::runtime_error("Texture stage initialization mismatch");
            }
        };
        for (unsigned slot=0;slot<4;++slot) for (unsigned k=0;k<7;++k) {
            if (!backendReadState(rt::commandContext,{F::TextureStage,slot,keys[k]},&saved[slot][k]))
                throw std::runtime_error("Texture stage unavailable");
            backendApplyState(rt::commandContext,{F::TextureStage,slot,keys[k],3u+slot});
        }
        call(2,60,handle);
        fo2_reset_texture_stages();
        call(2,61,handle,out);
        const auto stages=guest[out/4];
        consume();
        checkStages(false);
        call(11,5,stages);
        call(11,2,stages);
        consume();
        checkStages(true);
        backendApplyState(rt::commandContext,{F::TextureStage,0,D3DTSS_ALPHAOP,D3DTOP_DISABLE});
        fo2_reset_texture_stages();
        consume();
        checkStages(true);
        for (unsigned slot=0;slot<4;++slot) for (unsigned k=0;k<7;++k)
            backendApplyState(rt::commandContext,{F::TextureStage,slot,keys[k],saved[slot][k]});
        std::puts("[Metal check] Four native texture stages and recorded defaults passed");
    }
    {
        using F=fo2render::StateField;
        // The lifted render keys and test payloads are independent of the
        // translation table. Include nonzero floating-point bias bit patterns.
        struct Sample { Fo2RasterProperty property; uint32_t key,value; };
        constexpr Sample cases[]={
            {FO2_RASTER_DEPTH_TEST,7,1},{FO2_RASTER_FILL,8,3},{FO2_RASTER_SHADE,9,2},
            {FO2_RASTER_DEPTH_WRITE,14,1},{FO2_RASTER_ALPHA_TEST,15,1},
            {FO2_RASTER_SOURCE_BLEND,19,5},{FO2_RASTER_DESTINATION_BLEND,20,6},
            {FO2_RASTER_CULL,22,2},{FO2_RASTER_DEPTH_FUNC,23,4},{FO2_RASTER_ALPHA_REF,24,128},
            {FO2_RASTER_ALPHA_FUNC,25,5},{FO2_RASTER_DITHER,26,1},{FO2_RASTER_BLEND,27,1},
            {FO2_RASTER_SPECULAR,29,1},{FO2_RASTER_TEXTURE_FACTOR,60,0xfedcba98u},
            {FO2_RASTER_CLIPPING,136,1},{FO2_RASTER_LIGHTING,137,1},{FO2_RASTER_AMBIENT,139,0xdeadbeefu},
            {FO2_RASTER_LOCAL_VIEWER,142,1},{FO2_RASTER_NORMALIZE_NORMALS,143,1},
            {FO2_RASTER_DIFFUSE_SOURCE,145,1},{FO2_RASTER_SPECULAR_SOURCE,146,2},
            {FO2_RASTER_AMBIENT_SOURCE,147,1},{FO2_RASTER_EMISSIVE_SOURCE,148,2},
            {FO2_RASTER_SLOPE_DEPTH_BIAS,175,0xbf800000u},{FO2_RASTER_DEPTH_BIAS,195,0x38000000u}
        };
        static_assert(std::size(cases)==FO2_RASTER_COUNT);
        uint32_t saved[FO2_RASTER_COUNT]{};
        rt::forgetShadow();
        for (const auto& test:cases) {
            if (!backendReadState(rt::commandContext,{F::Raster,0,test.key},&saved[test.property]))
                throw std::runtime_error("Initial raster state unavailable");
            fo2_set_raster(test.property,test.value);
            if (call(2,58,handle,test.key,out) || guest[out/4]!=test.value)
                throw std::runtime_error("Native raster shadow mismatch");
            const auto before=rt::filtered;
            fo2_set_raster(test.property,test.value);
            if (rt::filtered!=before+1) throw std::runtime_error("Repeated raster write queued");
        }
        consume();
        for (const auto& test:cases) {
            uint32_t actual=0;
            if (!backendReadState(rt::commandContext,{F::Raster,0,test.key},&actual) || actual!=test.value)
                throw std::runtime_error("Native raster backend mismatch");
            fo2_set_raster(test.property,saved[test.property]);
        }
        consume();
        std::puts("[Metal check] All 26 native raster properties, readback and duplicate filtering passed");
    }
    backendApplyState(rt::commandContext,{fo2render::StateField::Raster,0,D3DRS_CULLMODE,previous});
    // Reuse both the address and the backend object. Only the creation
    // serial distinguishes the retired submission from a new one.
    rt::enabled=true;
    const auto stale=fo2GroupContext();
    releaseGuest(handle);
    if (!stale || fo2GroupCurrent(stale)) throw std::runtime_error("Retired group still current");
    next=handle;
    device->retain();
    const auto recycled=wrap(device,Kind::Device);
    if (recycled!=handle || !rt::rememberDevice(recycled))
        throw std::runtime_error("Group context recycling fixture failed");
    const auto fresh=fo2GroupContext();
    const auto beforeRecycle=rt::head.load();
    const float* clip=nullptr;
    if (!fresh || fo2GroupCurrent(stale) || fo2GroupCurrent({}) ||
        fo2GroupBindings(stale,0,0,nullptr,clip) || fo2QueueBufferBinding(stale,false,0,0) ||
        fo2QueueMaterialBatch(stale,{0,1,0,2},nullptr) || beforeRecycle!=rt::head.load() ||
        !fo2GroupBindings(fresh,0,0,nullptr,clip))
        throw std::runtime_error("Stale group reached recycled context");
    std::puts("[Metal check] Group generation rejected after device key reuse");
    // Hand the idle fixture over to a real worker for the synchronous reset.
    consume();
    delete[] rt::queue;rt::queue=nullptr;
    {
        using R=fo2render::ResetResult;
        rt::start();
        struct Stop { ~Stop(){rt::stop();} } stop;
        const auto previous=fo2GroupContext();
        rt::viewportKnown=rt::scissorKnown=rt::scissorEnabledKnown=true;
        rt::shadow->rsValid[0]=true;
        auto& locked=rt::surfaceShadows[handle];
        locked.locked=true;
        const auto producer=std::this_thread::get_id();
        unsigned attempts=0;
        auto submit=[&] {
            if (rt::viewportKnown || rt::scissorKnown || rt::scissorEnabledKnown ||
                rt::shadow->rsValid[0] || !locked.stale || std::this_thread::get_id()==producer)
                throw std::runtime_error("Reset reused stale state");
            return ++attempts==1 ? R::Lost : R::Ready;
        };
        if (!previous || orderedReset(false,submit)!=R::Unavailable || attempts || !fo2GroupCurrent(previous) ||
            orderedReset(true,submit)!=R::Lost || !deviceResetPending || fo2GroupContext() ||
            orderedReset(false,submit)!=R::Unavailable || !deviceResetPending ||
            orderedReset(true,submit)!=R::Ready || deviceResetPending || attempts!=2 ||
            !fo2GroupContext() || fo2GroupCurrent(previous))
            throw std::runtime_error("Presentation reset retry failed");
        rt::surfaceShadows.erase(handle);
        std::puts("[Metal check] Presentation reset invalidation, loss, unavailable window and retry passed");
    }
    releaseGuest(recycled);
    rt::head=0;rt::tail=0;
    if (rt::commandContext || rt::deviceHandle || rt::deviceDescriptor || rt::deviceSerial)
        throw std::runtime_error("Retired frame context still bound");
    rt::forgetShadow();
    guestBase=nullptr;allocateGuest=nullptr;freeGuest=nullptr;
    std::puts("[Metal check] FIFO state recording, live reads, snapshot and early retirement passed");
}
// Exercise ordered parent and child retirement without creating a device.
// The mock models a surface owned by a binding and by its texture container.
#ifdef FO2_D3DX_LIFTED
bool fo2MatchesDescriptor(uint32_t handle,uint32_t descriptor);
extern "C" unsigned fo2_submit_state(uint32_t,uint32_t,uint32_t,uint32_t,const uint32_t*);
#endif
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
            auto i=rt::tail.load();rt::consumer.exec(rt::queue[i&(rt::queueSize-1)]);rt::tail=i+1;}}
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
            const auto before=rt::head.load();
#ifdef FO2_D3DX_LIFTED
            const uint64_t high=uint64_t(table)<<32;
            if (!table || fo2ResourceRef(h,false)!=(high|2) || fo2ResourceRef(h,true)!=(high|1) ||
#else
            auto* entry=rt::cachedObject(h);
            if (table || !entry || !entry->serial || entry->references!=1 ||
                ++entry->references!=2 || releaseGuest(h)!=1 ||
#endif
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
                if (!rt::queueLastRelease(h,objects.at(h)) || rt::cachedObject(h) ||
                    retired.load()!=before || rt::head.load()!=1)
                    throw std::runtime_error("Resource retirement did not preserve the queued owner");
                rt::consumer.exec(rt::queue[0]);rt::head=0;rt::tail=0;freed.clear();
                if (retired.load()!=before+1) throw std::runtime_error("Resource not released exactly once");
            }
        }
        checkRefs(surfaceHandle);
        if(wrap(parent,Kind::Texture)!=parentHandle || parent->refs!=2 ||
           releaseGuest(parentHandle)!=1 || parent->refs!=2 || rt::head.load())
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
            if (!rt::createBufferAsync(27,args,&words,&status) || words!=7 || status)
                throw std::runtime_error("Native index buffer creation failed");
            const auto handle=*static_cast<uint32_t*>(pointer(out));
            const auto& object=objects.at(handle);
            std::weak_ptr<void> lifetime=object.owner;
            if (object.fixture || !object.geometry || object.geometry->indexBytes!=4 ||
                rt::bufferShadows.at(handle).guest)
                throw std::runtime_error("Premature dynamic buffer mirror");
            const uint32_t src=0x12345678;
            rt::enabled=true;
            if (!fo2UploadGroupGeometry(handle,4,&src,4,false) || rt::bufferShadows.at(handle).guest)
                throw std::runtime_error("Direct update allocated a guest mirror");
            while (rt::tail.load()!=rt::head.load()) {
                auto i=rt::tail.load();rt::consumer.exec(rt::queue[i&(rt::queueSize-1)]);rt::tail=i+1;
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
            if(o.fixture || !o.geometry || o.geometry->indexBytes!=(index ? 2u : 0u))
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
            if (lifetime.expired() || rt::cachedObject(handle))
                throw std::runtime_error("Invalid queued geometry lifetime");
            rt::enabled=savedEnabled;
            while(rt::tail.load()!=rt::head.load()){
                auto i=rt::tail.load();rt::consumer.exec(rt::queue[i&(rt::queueSize-1)]);rt::tail=i+1;
            }
            if(!lifetime.expired() || storage->version!=3 || storage->bytes[4]!=1 || storage->bytes[8]!=9 ||
               storage->bytes[3] || storage->bytes[12] || storage.use_count()!=1)
                throw std::runtime_error("Queued geometry lost data or retained a retired handle");
        }
        rt::head=0;rt::tail=0;freed.clear();
        std::puts("[Metal check] CPU geometry: direct references and queued copies survive guest retirement");
#ifdef FO2_D3DX_LIFTED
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
#endif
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
        auto queuedOwner=[](const rt::Cmd& cmd) -> const void* {
            if (cmd.op!=rt::OpRelease || !cmd.obj || !cmd.retire) return nullptr;
            return static_cast<const std::shared_ptr<void>*>(cmd.obj)->get();
        };
        if(!objects.empty()||!addresses.empty()||
           freed.size()!=2||rt::cachedObject(surfaceHandle)||rt::head.load()!=2 ||
           queuedOwner(rt::queue[0])!=surface || queuedOwner(rt::queue[1])!=parent)
            throw std::runtime_error("Reset retained a zero-reference surface/parent wrapper");
        rt::consumer.exec(rt::queue[0]);rt::tail=1;
        rt::consumer.exec(rt::queue[1]);rt::tail=2;
        if(destroyed.load())throw std::runtime_error("Queued release destroyed a still-bound surface");
        freed.clear();
#ifdef FO2_D3DX_LIFTED
        resetDescriptors();
        if (freed.size()!=1 || freed.front()!=block || !descriptorUses.empty())
            throw std::runtime_error("Guest teardown retained exhausted descriptor");
#endif
        binding=false;surface->release();
        if(destroyed.load()!=2)throw std::runtime_error("Reset binding/parent ownership did not retire cleanly");
        cleanup();
        std::puts("[Metal check] CPU reset: surfaces/parents retired, cached handles invalidated, binding ownership preserved");
        return 0;
    }catch(...){cleanup();throw;}
}
void fo2CheckHostSession() {
    using namespace fo2render;
    const Presentation request{16,16,D3DFMT_A8R8G8B8,true,D3DFMT_D24S8};
    auto open=[&]{return openSession(nullptr,request);};
    auto idle=[] {
        if (hostSession.context || hostSession.textureBudgetBytes ||
            rt::commandContext || rt::deviceSerial || rt::deviceHandle || rt::deviceDescriptor ||
            rt::enabled || rt::running || rt::queue || rt::worker.joinable() || !objects.empty())
            throw std::runtime_error("Incomplete host session cleanup");
    };
    idle();
    if (!fo2_session_probe() || !fo2_session_probe() || fo2_session_open(0) ||
        (!hostWindow() && fo2_session_open(0x008DA410u)))
        throw std::runtime_error("Session probe or missing window failed");
    idle();
    if (startSession([&]() {
        auto partial=open();
        partial.textureBudgetBytes=0;
        return partial;
    })) throw std::runtime_error("Published incomplete session");
    idle();
    struct Failure {};
    try {
        startSession([&]() -> Session {
            auto partial=open();
            throw Failure{};
        });
        throw std::runtime_error("Session startup swallowed worker failure");
    } catch (const Failure&) {}
    idle();
    fo2guest::GroupContext stale{};
    for (unsigned attempt=0;attempt<2;++attempt) {
        if (startSession(open)!=(512u<<20) || startSession(open) ||
            rt::deviceHandle || rt::deviceDescriptor || !objects.empty() ||
            !fo2GroupContext() || fo2GroupCurrent(stale))
            throw std::runtime_error("Invalid host session publication");
        stale=fo2GroupContext();
        std::weak_ptr<CommandContext> owner=hostSession.context;
        auto snapshot=backendAllocateSnapshot(rt::commandContext);
        if (!snapshot) throw std::runtime_error("Missing native session snapshot");
        rt::SyncSlot slot;
        slot.fn=[&] {
            if (owner.expired() || !rt::commandContext)
                throw std::runtime_error("Session released before queued work");
        };
        rt::Cmd command{};
        command.op=rt::OpFunction;
        command.sync=&slot;
        rt::push(command);
        if (!attempt) fo2_session_close();
        else fo2guest::shutdownSession();
        fo2_session_close();
        if (owner.expired() || fo2GroupCurrent(stale))
            throw std::runtime_error("Retained snapshot revived or lost its retired session");
        snapshot.reset();
        if (!slot.done || slot.error || !owner.expired() || fo2GroupCurrent(stale))
            throw std::runtime_error("Host session FIFO retirement failed");
        idle();
    }
    std::puts("[Metal check] Host session probe, partial startup, worker failure, restart and ordered shutdown passed");
}
