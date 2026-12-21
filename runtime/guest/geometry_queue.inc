bool fo2guest::GeometryQueue::ready() {
    return rt::commandContext && rt::queue;
}
bool fo2guest::GeometryQueue::asynchronous() {
    return bool(rt::asyncBuffersOn());
}
uint32_t fo2guest::GeometryQueue::allocate(uint32_t bytes,unsigned indexBytes,bool dynamic,bool deferred) {
    auto create=[&]{return publishGeometry(backendAllocateGeometry(bytes,indexBytes,dynamic),true);};
    const auto handle=deferred ? create() : orderedResource(create);
    if (!handle) return 0;
    if (deferred) {
        rt::rememberFreshBuffer(handle,bytes,dynamic);
        ++rt::statAsyncCreates;
    }
    ++rt::resourceStats.buffers;
    return handle;
}
fo2guest::GeometryView fo2guest::GeometryQueue::lookup(uint32_t handle) {
    auto* obj=rt::cachedObject(handle);
    if (!obj || !obj->references || !obj->geometry ||
        (obj->kind!=Kind::VertexBuffer && obj->kind!=Kind::IndexBuffer)) return {};
    auto it=rt::bufferShadows.find(handle);
    return {obj->geometry->size,obj->kind==Kind::IndexBuffer,bool(obj->staging.guest),
            it!=rt::bufferShadows.end() && (it->second.locked || it->second.temp)};
}
uint32_t fo2guest::GeometryQueue::map(uint32_t handle,uint32_t offset,uint32_t bytes,uint32_t output,uint32_t flags) {
    auto* entry=rt::cachedObject(handle);
    ++rt::resourceStats.locks;
    uint32_t status=0;
    if (rt::queue && rt::mapGeometry(handle,*entry,offset,bytes,output,flags,&status)) return status;
    ++rt::resourceStats.slow;
    return orderedResource([&]{return stageGeometry(*entry,offset,bytes,output,flags);});
}
uint32_t fo2guest::GeometryQueue::unmap(uint32_t handle,bool staged) {
    ++rt::resourceStats.unlocks;
    if (staged) {
        ++rt::resourceStats.slow;
        auto* entry=rt::cachedObject(handle);
        return orderedResource([&]{return finishGeometry(handle,*entry);});
    }
    uint32_t status=0;
    return rt::unmapGeometry(handle,&status) ? status : uint32_t(keys::status::INVALIDCALL);
}
uint32_t fo2guest::GeometryQueue::release(uint32_t handle,bool declaration) {
    auto* entry=rt::cachedObject(handle);
    if (!entry || !entry->references ||
        (declaration ? entry->kind!=Kind::Declaration || !entry->pipeline : !entry->geometry))
        throw std::runtime_error(declaration ? "Invalid declaration release" : "Invalid geometry release");
    ++rt::referenceStats.released;
    if (entry->references>1) return --entry->references;
    if (rt::enabled && rt::queueLastRelease(handle,*entry)) return 0;
    return orderedResource([&]{return releaseGuest(handle);});
}
bool fo2guest::GeometryQueue::bind(bool index,uint32_t handle,uint32_t stride) {
    return rt::shadow && rt::submitGeometry(index,0,handle,0,stride,rt::commandContext,true);
}
bool fo2guest::GeometryQueue::current(GroupContext context) {
    return fo2GroupCurrent(context);
}
bool fo2guest::GeometryQueue::canUpload() {
    return rt::enabled && !rt::recordingBlock;
}
fo2guest::GeometryMirror fo2guest::GeometryQueue::mirror(uint32_t handle,uint32_t size) {
    auto& mirror=rt::bufferShadows[handle];
    mirror.size=size;
    mirror.touched=true;
    return GeometryMirror{static_cast<uint8_t*>(pointer(mirror.guest)),&mirror.written};
}
void fo2guest::GeometryQueue::upload(uint32_t handle,uint32_t offset,const void* source,uint32_t bytes,bool discard) {
    auto* storage=rt::cachedObject(handle)->geometry;
    rt::BufferShadow span;
    span.offset=offset;
    span.lockSize=bytes;
    span.flags=discard ? keys::lock::DISCARD : 0;
    auto pin=trackGeometry(handle,storage,offset,source,bytes,discard);
    rt::queueBufferUpload(storage,span,source,std::move(pin));
    ++rt::resourceStats.groupWrites;
}
uint32_t fo2guest::GeometryQueue::declaration(const AttributeRecord* records,unsigned count) {
    if (!records || !count || count>65 || records[count-1].stream!=0xff) return 0;
    input::VertexField elements[65];
    static_assert(sizeof(elements[0])==sizeof(*records));
    std::memcpy(elements,records,count*sizeof(*records));
    noteVertexDeclaration(elements);
    return publishProgram(fo2guest::program::readDeclaration(elements,count),true);
}
bool fo2guest::GeometryQueue::setDeclaration(uint32_t key) {
    return rt::commandContext && rt::queue &&
        rt::submitBinding({fo2render::StateField::Declaration},key,rt::commandContext,true);
}
