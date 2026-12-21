// The registry owns wrappers. Only native storage crosses into the image frontend.

bool fo2guest::ImageQueue::ready() {
    return bool(rt::queue);
}
bool fo2guest::ImageQueue::device() {
    return bool(rt::commandContext);
}
bool fo2guest::ImageQueue::supportsDepth(uint32_t tag) {
    return backendSupportsDepth(tag);
}
uint32_t fo2guest::ImageQueue::depth(uint32_t width,uint32_t height,uint32_t tag) {
    auto* device=rt::commandContext;
    return orderedResource([&]{return publishSurface(backendDepthSurface(device,width,height,tag),true);});
}
uint32_t fo2guest::ImageQueue::create(ImageAllocation a) {
    auto* device=rt::commandContext;
    ImageRequest request{a.width,a.height,a.levels,a.faces,a.usage,uint32_t(a.format),uint32_t(a.pool),true};
    ++rt::resourceStats.textures;
    auto handle=rt::allocateUploadImage(device,request,a.blocks);
    return handle ? handle : orderedResource([&]{return allocateImage(device,request);});
}
std::shared_ptr<fo2render::Image> fo2guest::ImageQueue::image(uint32_t handle) {
    return rt::textureImage(handle);
}
void fo2guest::ImageQueue::countQuery(bool extent) {
    if (extent) ++rt::surfaceStats.extents; else ++rt::surfaceStats.levelCounts;
}
bool fo2guest::ImageQueue::copy(uint32_t src,uint32_t dst) {
    if (!rt::copyTexture(src,dst)) return false;
    ++rt::surfaceStats.textureCopies;
    return true;
}
bool fo2guest::ImageQueue::busy(uint32_t handle,uint32_t index) {
    auto key=lockKey(handle,index);
    return rt::texLocks.count(key) || resourceLocks.count(key);
}
bool fo2guest::ImageQueue::aliased(uint32_t handle) {
    auto* obj=rt::cachedObject(handle); return !obj || obj->children!=0;
}
uint32_t fo2guest::ImageQueue::view(uint32_t handle,uint32_t face,uint32_t level) {
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    return publishMipView(handle,objects.at(handle),face,level);
}
bool fo2guest::ImageQueue::stageMip(UploadMip mip,bool end,bool single,uint32_t out,uint32_t rect,uint32_t flags) {
    rt::dropSurfaceShadows(mip.texture);
    if (end) {
        ++rt::resourceStats.mipEnds;
        return single && rt::endMipWrite(mip.texture,mip.level);
    }
    ++rt::resourceStats.mipBegins;
    if (single && rt::queue && rt::beginMipWrite(mip.texture,mip.level,out,rect,flags)) return true;
    ++rt::resourceStats.orderedMaps;
    return false;
}
bool fo2guest::ImageQueue::surface(uint32_t handle,bool begin) {
    auto* obj=rt::cachedObject(handle);
    if (!obj || obj->kind!=Kind::Surface || !obj->references) return false;
    if (begin) {
        auto it=rt::surfaceShadows.find(handle);
        if (resourceLocks.count(lockKey(handle,0)) || (it!=rt::surfaceShadows.end() &&
            rt::surfaceShadowMatches(it->second,obj) && it->second.locked)) return false;
    }
    ++rt::surfaceStats.locks;
    return true;
}
bool fo2guest::ImageQueue::stageSurface(uint32_t h,bool end,uint32_t out,uint32_t rect,uint32_t flags) {
    return rt::queue && rt::mapSurfaceShadow(h,end,out,rect,flags);
}
uint32_t fo2guest::ImageQueue::map(uint32_t h,UploadMip mip,bool cube,uint32_t out,uint32_t rect,uint32_t flags) {
    return orderedResource([&]{
        auto* area=static_cast<const input::Region*>(pointer(rect));
        if (!mip.texture) return uint32_t(mapGuestPixels(h,Kind::Surface,0,0,out,area,flags));
        return uint32_t(mapGuestPixels(h,cube ? Kind::Cube : Kind::Texture,mip.face,mip.level,out,area,flags));
    });
}
uint32_t fo2guest::ImageQueue::finish(uint32_t h,uint32_t index) {
    return orderedResource([&]{return finishPixels(h,index);});
}
uint32_t fo2guest::ImageQueue::release(uint32_t handle) {
    auto* object=rt::cachedObject(handle);
    if (!object || !object->references || (!object->texture && object->kind!=Kind::Surface))
        throw std::runtime_error("Invalid image release");
    if (object->kind==Kind::Surface) {
        ++rt::frameStats.surfaceRefs;
        if (object->references==1) ++rt::frameStats.retired;
    }
    else ++rt::referenceStats.released;
    if (object->references>1) return --object->references;
    if (rt::enabled && rt::queueLastRelease(handle,*object)) return 0;
    return orderedResource([&]{return releaseGuest(handle);});
}
bool fo2guest::ImageQueue::prepareWrite(uint32_t handle) {
    return prepareSurfaceWrite(handle);
}
bool fo2guest::ImageQueue::access(uint32_t handle,UploadMip mip,bool ordered,const fo2guest::PixelAccess& access) {
    auto visit=[&]() -> uint32_t {
        auto it=objects.find(handle);
        if (it==objects.end() || (ordered && resourceLocks.count(lockKey(handle,mip.face*32+mip.level)))) return 0;
        const auto& entry=it->second;
        auto target=uploadTarget(entry,mip);
        input::SurfaceRecord desc{};
        if (!target.storage || input::failed(backendDescribe(target,&desc))) return 0;
        describeOriginal(handle,&desc);
        return access({target,{desc.Width,desc.Height,uint32_t(desc.Format)},entry.compressed,
                       mip.texture ? entry.kind==Kind::Texture : entry.kind==Kind::Surface && entry.parent});
    };
    if (ordered) return orderedResource(visit)!=0;
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    return visit()!=0;
}
uint32_t fo2guest::ImageQueue::capture(const fo2guest::FrameAccess& access) {
    auto* device=rt::commandContext;
    if (!device) return keys::status::INVALIDCALL;
    return orderedResource([&]{
        auto snapshot=backendCaptureFrame(device,fo2guest::textureDescriptor(keys::format::A8R8G8B8,0,keys::pool::SYSTEMMEM));
        return accessFrame(snapshot.get(),access);
    });
}
Fo2CopyResult fo2guest::ImageQueue::copyColor(uint32_t handle,uint32_t width,uint32_t height) {
    return rt::copyColorToMip(handle,width,height);
}
bool fo2guest::ImageQueue::bindMip(uint32_t handle,bool cube,unsigned face,unsigned level) {
    return rt::bindMipTarget(handle,cube,face,level);
}
bool fo2guest::ImageQueue::bindDepth(uint32_t handle) {
    auto* entry=handle ? rt::cachedObject(handle) : nullptr;
    auto* depth=entry ? entry->surface : nullptr;
    if (handle && !depth)
        return false;
    rt::depthBinding={pinStorage(depth),true};
    rt::publishState({fo2render::StateField::DepthTarget,0,0,0,depth},rt::commandContext);
    return true;
}
bool fo2guest::ImageQueue::save() {
    return rt::saveTargets();
}
int fo2guest::ImageQueue::restore() {
    return rt::restoreTargets();
}
fo2render::TexturePath fo2guest::ImageQueue::path() {
    if (hostSession.context || (rt::deviceHandle && rt::rememberDevice(rt::deviceHandle)))
        return backendTexturePolicy(rt::commandContext).select(true,true);
    return fo2render::TexturePath::RGBA;
}
std::shared_ptr<CompressedTexture> fo2guest::ImageQueue::shadow(uint32_t handle) {
    auto* obj=rt::cachedObject(handle);
    return obj && obj->pixels.storage ? obj->compressed.texture : nullptr;
}
void fo2guest::ImageQueue::blocks(uint32_t handle,Levels levels,Levels astc) {
    auto* obj=rt::cachedObject(handle);
    auto upload=std::make_unique<rt::BlockUpload>();
    upload->target=obj->pixels.storage;
    upload->shadow=obj->compressed.texture;
    upload->levels=std::move(levels);
    upload->astc=std::move(astc);
    for (unsigned i=0;i<upload->levels.size();++i) rt::texTouched.insert((uint64_t(handle)<<32)|i);
    rt::Cmd cmd{};
    cmd.op=rt::OpBlockChain;
    rt::pushUpload(cmd,std::move(upload));
}
void fo2guest::ImageQueue::rgba(uint32_t handle,unsigned i,const fo2render::Bytes& blocks,fo2render::Bytes pixels) {
    auto* obj=rt::cachedObject(handle);
    rt::Cmd cmd{};
    cmd.op=rt::OpTexUpload;
    cmd.a[0]=i;
    cmd.a[1]=uint32_t(blocks.size());
    cmd.p0=rt::copyData(blocks.data(),blocks.size());
    auto job=rt::prepareDecode(cmd,obj->pixels,obj->compressed.texture,false);
    job->pixels=std::move(pixels);
    rt::texTouched.insert((uint64_t(handle)<<32)|i);
    rt::pushUpload(cmd,std::move(job));
}
