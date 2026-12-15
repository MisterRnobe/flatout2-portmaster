// The Zoom BFS reader refills a 16 KiB window for both read and seek.
// Streams are owned by the open guest object, including across threads.
#if defined(FO2_METAL) && defined(__APPLE__)
namespace {
std::map<uint32_t,fo2content::Bytes> preparedFiles;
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
        auto data=fo2content::modelFile(pack,raw,input);
        if (data.empty()) return 0;
        it=preparedFiles.emplace(file,std::move(data)).first;
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL FILE] offset=%u packed=%u raw=%u\n",offset,packed,raw);
    }
    if (it==preparedFiles.end()) return 0;
    const auto& data=it->second;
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
