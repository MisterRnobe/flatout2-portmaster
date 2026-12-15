// Fill Zoom's initialized node arrays. The game still owns the array
// prefixes, strings, surface pointer vectors and their destructors.
#if defined(FO2_METAL) && defined(__APPLE__)
namespace {
void buildModelGroup(uint32_t dest,uint32_t surfaces,const fo2content::ObjectRow& row) {
    std::memcpy(ptr(dest+8,40),row.bounds.data(),40);
    // Resolve every ordinal before entering guest code. callGuest can
    // release the machine lock, so no FAC1 pointer may survive that call.
    std::vector<uint32_t> links;
    links.reserve(row.refs.size());
    for (auto id:row.refs) links.push_back(surfaces+sizeof(fo2guest::ModelSurface)*id);
    const auto bytes=uint32_t(links.size()*4);
    auto begin=read32(dest+0x30);
    auto limit=read32(dest+0x38);
    if (limit<begin || (!begin && limit)) fo2_model_failure(0x58dbf5);
    if (bytes>limit-begin) {
        // Use the game's realloc so later growth and destruction remain valid.
        begin=callGuest(0x6035e0,{begin,bytes},8);
        if (!begin) fo2_model_failure(0x58dc02);
        limit=begin+bytes;
    }
    if (bytes) {
        if (!memory->writable(begin,bytes)) fo2_model_failure(0x58dc21);
        std::memcpy(ptr(begin,bytes),links.data(),bytes);
    }
    write32(dest+0x30,begin);
    write32(dest+0x34,begin+bytes);
    write32(dest+0x38,limit);
}

void buildModelMesh(uint32_t dest,uint32_t groups,const fo2content::ObjectRow& row) {
    // MESH has three inline (group, distance) pairs. The first group
    // supplies the bounds used by the game for the whole mesh.
    if (row.refs.size()>3 || (!groups && !row.refs.empty())) fo2_model_failure(0x58df06);
    float spacing;
    std::memcpy(&spacing,ptr(0x67dbe8,4),4);
    for (uint32_t j=0;j<row.refs.size();++j) {
        const auto group=groups+60*row.refs[j];
        const float distance=float(j)*spacing;
        write32(dest+0xf0+8*j,group);
        std::memcpy(ptr(dest+0xf4+8*j,4),&distance,4);
        if (!j) std::memcpy(ptr(dest+0x14,40),ptr(group+8,40),40);
    }
    write32(dest+0x108,uint32_t(row.refs.size()));
}
}
#endif

extern "C" void fo2_model_build_nodes(uint32_t stack,uint32_t root,unsigned kind) {
#if defined(FO2_METAL) && defined(__APPLE__)
    std::lock_guard<MachineMutex> guard(machine);
    ModelCalls calls;
    if (kind>2 || g_esp!=stack || std::getenv("FO2_COMPARE_MODEL_OBJECTS"))
        fo2_model_failure(0x58da06);
    constexpr uint32_t strides[]={60,288,240};
    const auto file=read32(stack+0x4c);
    const auto count=read32(root+4+4*kind);
    const auto base=read32(root+0x14+4*kind);
    const auto indexSlot=stack+(kind==1 ? 0x18 : 0x10);
    const auto first=read32(indexSlot);
    if (!base || first>=count || count>4096 || !memory->writable(base,count*strides[kind]))
        fo2_model_failure(0x58da94);
    for (uint32_t i=first;i<count;++i) {
        const auto it=preparedFiles.find(file);
        if (it==preparedFiles.end() || pendingModelIO()) fo2_model_failure(0x58da94);
        const auto& model=it->second.model;
        const auto& table=model.objects[kind];
        if (table.size()!=count) fo2_model_failure(0x58da94);
        const auto& row=table[i];
        const auto pos=read32(file+0x4008)-model.tailOffset;
        // A secondary entry can resume midway through the current group's
        // links. Rebuild that vector from the start using its allocation.
        const bool resume=!kind && i==first && pos>=row.links && pos<=row.end && (pos-row.links)%4==0;
        if (pos!=row.begin && !resume) fo2_model_failure(0x58da9e);
        const auto dest=base+strides[kind]*i;
        const auto end=model.tailOffset+row.end;
        const auto links=unsigned(row.refs.size());
        write32(indexSlot,i);
        write32(stack+0x14,strides[kind]*i);
        if (!kind) {
            buildModelGroup(dest,read32(root+0x10),row);
        } else {
            if (row.length>=0x4000) fo2_model_failure(0x58dde0);
            const auto matrix=model.tail.data()+row.data+(kind==1 ? 8 : 4);
            std::memcpy(ptr(dest+0x40,64),matrix,64);
            std::memcpy(ptr(dest+0x80,64),matrix,64);
            if (kind==1) buildModelMesh(dest,read32(root+0x14),row);
            std::memcpy(ptr(file+4,row.length+1),model.tail.data()+row.name,row.length+1);
            g_eax=file+4;
            g_ecx=dest+0xcc;
            callGuest(0x402030,{row.length});
        }
        advanceModelFile(file,end);
        if (fo2content::verify() && !fo2_model_node(stack,root,kind,2,nullptr))
            fo2_model_failure(0x58df93);
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL NODE] mode=direct kind=%u slot=%u links=%u\n",kind,i,links);
    }
    write32(indexSlot,count);
    write32(stack+0x14,count*strides[kind]);
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL BUILD] nodes=%u count=%u\n",kind,count-first);
#else
    fo2_model_failure(0x58da06);
#endif
}
