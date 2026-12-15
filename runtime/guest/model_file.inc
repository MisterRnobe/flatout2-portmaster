// The Zoom BFS reader refills a 16 KiB window for both read and seek.
// Streams are owned by the open guest object, including across threads.
#if defined(FO2_METAL) && defined(__APPLE__)
namespace {
struct PreparedModelFile {
    fo2content::Bytes bytes;
    fo2content::SurfaceTable table;
};
std::map<uint32_t,PreparedModelFile> preparedFiles;
}
#endif
extern "C" int fo2_model_window(uint32_t file,int closing) {
#if defined(FO2_METAL) && defined(__APPLE__)
    std::lock_guard<MachineMutex> guard(machine);
    if (closing) {
        preparedFiles.erase(file);
        return 0;
    }
    const auto position=read32(file+0x4008);
    auto it=preparedFiles.find(file);
    if (!position) {
        if (it!=preparedFiles.end()) preparedFiles.erase(it);
        const auto raw=read32(file+0x4010),packed=read32(file+0x4074);
        auto& pack=fo2content::assets();
        if (!pack.hasModelFile(raw,packed)) return 0;
        const auto archive=read32(file+0x4024);
        if (!archive || !memory->readable(archive,4)) return 0;
        auto fd=fileHandles.find(read32(archive));
        if (fd==fileHandles.end()) return 0;
        const auto offset=read32(file+0x4078);
        fo2content::Bytes input(packed);
        if (::pread(fd->second,input.data(),packed,offset)!=ssize_t(packed)) return 0;
        PreparedModelFile data;
        data.bytes=fo2content::modelFile(pack,raw,input,&data.table);
        if (data.bytes.empty()) return 0;
        it=preparedFiles.emplace(file,std::move(data)).first;
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL FILE] offset=%u packed=%u raw=%u\n",offset,packed,raw);
    }
    if (it==preparedFiles.end()) return 0;
    const auto& data=it->second.bytes;
    if (position>=data.size()) return 0;
    const auto count=std::min<size_t>(0x4000,data.size()-position);
    std::memcpy(ptr(file+4,count),data.data()+position,count);
    write32(file+0x402c,count);
    write32(file+0x4030,0);
    return 1;
#else
    return 0;
#endif
}

// At 0x58D888 the guest has allocated the entire array and resolved its
// material and stream tables. Commit all surfaces or leave the cursor and
// allocation untouched for the original loop. In comparison mode the hook
// runs after the original loop with EDI pointing just beyond the array.
extern "C" int fo2_model_surfaces(uint32_t stack,uint32_t dest,int after) {
#if defined(FO2_METAL) && defined(__APPLE__)
    static const bool compare=std::getenv("FO2_COMPARE_MODEL_SURFACES")!=nullptr;
    if (compare!=bool(after)) return 0;
    std::lock_guard<MachineMutex> guard(machine);
    const auto file=read32(stack+0x4c);
    auto it=preparedFiles.find(file);
    if (it==preparedFiles.end()) return 0;
    const auto& table=it->second.table;
    const auto count=read32(stack+0x5c);
    const auto streams=read32(stack+0x24);
    if (count!=table.surfaces.size() || !count || table.materials>512 ||
        table.materials!=read32(stack+0xa0) || read32(stack+0xc4)!=0x20000 ||
        !streams || !memory->readable(streams,20*table.streams.size())) return 0;
    const uint32_t end=table.offset+48*count;
    if (read32(file+0x4008)!=(after ? end : table.offset)) return 0;
    const uint32_t size=count*sizeof(fo2guest::ModelSurface);
    if (after) dest-=size;
    if (!dest || !memory->writable(dest,size)) return 0;
    // The guest read helper drains outstanding asynchronous work first.
    const auto manager=read32(0x8da72c);
    if (!after && manager && read32(manager+0x58)!=read32(manager+0x5c)) return 0;
    std::vector<fo2guest::ModelStream> live(table.streams.size());
    std::memcpy(live.data(),ptr(streams,live.size()*20),live.size()*20);
    for (size_t j=0;j<live.size();++j) {
        const auto& spec=table.streams[j];
        if (live[j].count!=spec.count || live[j].stride!=spec.stride ||
            live[j].layout!=spec.layout) return 0;
    }
    std::vector<fo2guest::ModelSurface> rows;
    rows.reserve(count);
    for (const auto& s:table.surfaces) {
        const auto mat=read32(stack+0x250+4*s.material);
        if (!mat || !memory->readable(mat,0x94)) return 0;
        auto row=fo2guest::makeSurface(s,live[s.vertexStream],live[s.indexStream],
                                       mat,read32(mat+0x14),read32(mat+0x90));
        if (!row) return 0;
        rows.push_back(*row);
    }
    if (after) {
        if (std::memcmp(ptr(dest,size),rows.data(),size))
            throw GuestStop("FAC1 surface object mismatch");
    } else {
        std::memcpy(ptr(dest,size),rows.data(),size);
        // Discard any remaining bytes from the old window. The next refill
        // starts at the object table, even when surfaces span several blocks.
        write32(file+0x4008,end);
        write32(file+0x402c,0);
        write32(file+0x4030,0);
        write32(stack+0x18,count);
        write32(stack+0x1c,0);
        write32(stack+0x20,rows.back().topology);
        write32(stack+0x54,rows.back().indices);
    }
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL SURFACES] mode=%s count=%u\n",after ? "compare" : "direct",count);
    return !after;
#else
    return 0;
#endif
}
