// Zoom retains ownership of strings, materials, stream arrays and buffers.
// callGuest restores the stack and checks the callee's calling convention.
// Preserve the argument registers we set before crossing that boundary.
#if defined(FO2_METAL) && defined(__APPLE__)
namespace {
struct ModelCalls {
    const uint32_t savedA=g_eax,savedC=g_ecx,savedD=g_edx,savedTarget=nfs_icall_va;
    ~ModelCalls() {
        g_eax=savedA;
        g_ecx=savedC;
        g_edx=savedD;
        nfs_icall_va=savedTarget;
    }

    uint32_t method(uint32_t receiver,uint32_t offset,const std::vector<uint32_t>& args) {
        if (!receiver) throw GuestStop("FAC1 missing buffer receiver");
        const auto table=read32(receiver);
        const auto kind=fo2_descriptor_kind(table);
        const auto target=kind ? fo2_method_token(kind,offset/4) : read32(table+offset);
        g_ecx=receiver;
        nfs_icall_va=target;
        return callGuest(target,args);
    }
};
}
#endif

extern "C" void fo2_model_build_materials(uint32_t stack,uint32_t root) {
#if defined(FO2_METAL) && defined(__APPLE__)
    std::lock_guard<MachineMutex> guard(machine);
    ModelCalls calls;
    const auto& materials=nativeModel(stack).materials;
    const auto count=materials.size();
    if (g_esp!=stack || !count || count>512 || !memory->writable(stack+0x250,4*count))
        fo2_model_failure(0x58d2a1);
    // D237..D284 initialized four 28-byte short strings with 12 bytes
    // of file arguments on the stack. Here stack is the caller's frame.
    for (unsigned i=0;i<4;++i) {
        const auto name=stack+0x130+28*i;
        write32(name+24,15);
        write32(name+20,0);
        *static_cast<uint8_t*>(ptr(name+4,1))=0;
    }
    for (uint32_t slot=0;slot<count;++slot) {
        const auto& materialRow=materials[slot];
        const auto scratch=read32(stack+0x4c);
        std::memcpy(ptr(stack+0x1a0,24),materialRow.parameters.data(),24);
        std::memcpy(ptr(stack+0x1c0,68),materialRow.parameters.data()+24,68);
        for (unsigned i=0;i<4;++i) {
            const auto& name=materialRow.names[i];
            if (name.size()>=0x4000) fo2_model_failure(0x58d2a1);
            std::memcpy(ptr(scratch,name.size()+1),name.c_str(),name.size()+1);
            g_eax=scratch;
            g_ecx=stack+0x130+28*i;
            callGuest(0x402030,{uint32_t(name.size())});
        }
        if (fo2content::verify()) {
            if (std::memcmp(ptr(stack+0x1a0,24),materialRow.parameters.data(),24) ||
                std::memcmp(ptr(stack+0x1c0,68),materialRow.parameters.data()+24,68))
                throw GuestStop("FAC1 material parameter mismatch");
            for (unsigned i=0;i<4;++i) {
                const auto& name=materialRow.names[i];
                const auto str=stack+0x130+28*i;
                const auto data=read32(str+24)<16 ? str+4 : read32(str+4);
                if (read32(str+20)!=name.size() || std::memcmp(ptr(data,name.size()+1),name.c_str(),name.size()+1))
                    throw GuestStop("FAC1 material string mismatch");
            }
        }
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL MATERIAL] mode=direct slot=%u\n",slot);
        write32(stack+0x9c,15);
        // The per-model factory is a cdecl callback with a context argument.
        const auto factory=read32(root+0x24);
        g_eax=root;
        g_ecx=stack+0x130;
        g_edx=read32(root+0x28);
        nfs_icall_va=factory;
        const auto material=callGuest(factory,{g_ecx,g_edx},8);
        if (!material) fo2_model_failure(0x58d544);
        write32(stack+0x250+4*slot,material);
    }
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL BUILD] materials=%zu\n",count);
#else
    fo2_model_failure(0x58d2a1);
#endif
}

extern "C" void fo2_model_build_streams(uint32_t stack,uint32_t root,uint32_t row) {
#if defined(FO2_METAL) && defined(__APPLE__)
    std::lock_guard<MachineMutex> guard(machine);
    ModelCalls calls;
    constexpr uint32_t step=sizeof(fo2guest::ModelStream);
    const auto& streams=nativeModel(stack).streams;
    uint32_t remaining=row ? read32(stack+0x1c) : uint32_t(streams.size());
    if (remaining>streams.size() ||
        (row && row!=read32(stack+0x24)+(streams.size()-remaining)*step))
        fo2_model_failure(0x58d5e0);
    if (g_esp!=stack || !remaining || remaining>256) fo2_model_failure(0x58d582);
    if (!row) {
        // Match the count prefix used by Zoom's array destructor.
        const uint32_t size=remaining*step;
        const auto allocation=callGuest(0x6035ce,{size+4},4);
        if (!allocation || !memory->writable(allocation,size+4)) fo2_model_failure(0x58d59a);
        write32(allocation,remaining);
        row=allocation+4;
        std::memset(ptr(row,size),0,size);
        write32(stack+0x24,row);
        write32(root+0x20,row);
    }
    const auto count=remaining;
    for (;remaining;--remaining,row+=step) {
        write32(stack+0x1c,remaining);
        if (!memory->writable(row,step)) fo2_model_failure(0x58d5e0);
        const auto& source=streams[streams.size()-remaining];
        fo2guest::ModelStream stream{source.type==fo2content::Vertices ? 1u : 2u,
                                     source.count,source.stride,source.layout,0};
        const auto device=read32(0x8da718);
        const bool vertices=stream.type==1;
        stream.handle=vertices
            ? calls.method(device,0xdc,{stream.layout,stream.stride,stream.count,8,1})
            : calls.method(device,0xe0,{stream.count,8,1});
        if (!stream.handle) fo2_model_failure(vertices ? 0x58d649 : 0x58d6f9);
        const auto dest=calls.method(stream.handle,vertices ? 12 : 8,{0,0,0});
        if (!dest) fo2_model_failure(vertices ? 0x58d669 : 0x58d719);
        const auto length=stream.count*stream.stride;
        const bool filled=length==source.bytes.size() && memory->writable(dest,length);
        if (filled) std::memcpy(ptr(dest,length),source.bytes.data(),length);
        calls.method(stream.handle,vertices ? 16 : 12,{});
        if (!filled) fo2_model_failure(vertices ? 0x58d695 : 0x58d72e);
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL STREAM] mode=direct kind=%u bytes=%u\n",stream.type,length);
        std::memcpy(ptr(row,step),&stream,step);
    }
    write32(stack+0x1c,0);
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL BUILD] streams=%u\n",count);
#else
    fo2_model_failure(0x58d582);
#endif
}
