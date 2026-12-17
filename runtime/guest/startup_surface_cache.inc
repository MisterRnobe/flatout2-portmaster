// Cache native compressed blocks before the normal texture upload.
constexpr unsigned startupSurfaceSlots = 5;
using StartupDigest = std::array<unsigned char, CC_SHA256_DIGEST_LENGTH>;

bool startupSurfaceCacheEnabled() {
    const char* setting = std::getenv("FO2_STARTUP_SURFACE_CACHE");
    return !setting || std::strcmp(setting, "0") != 0;
}

std::filesystem::path startupSurfaceCacheDir() {
    if (const char* path = std::getenv("FO2_STARTUP_SURFACE_CACHE_DIR"); path && *path)
        return path;
#ifdef FO2_IOS
    return {}; // The iOS host supplies its sandbox cache path.
#else
    std::array<char, 4096> path{};
    if (confstr(_CS_DARWIN_USER_CACHE_DIR, path.data(), path.size()) > path.size() || !path[0])
        return {};
    return std::filesystem::path(path.data()) / "FlatOut2Metal" / "startup-surfaces-v1";
#endif
}

StartupDigest startupSurfaceDigest(const void* bytes, size_t count) {
    StartupDigest digest{};
    CC_SHA256(bytes, static_cast<CC_LONG>(count), digest.data());
    return digest;
}

bool readStartupSurface(const std::filesystem::path& path, const StartupDigest& key,
                        std::vector<uint8_t>& pixels) {
    std::ifstream file(path, std::ios::binary);
    StartupDigest storedKey{}, checksum{};
    if (!file.read(reinterpret_cast<char*>(storedKey.data()), storedKey.size()) || storedKey != key ||
        !file.read(reinterpret_cast<char*>(checksum.data()), checksum.size()) ||
        !file.read(reinterpret_cast<char*>(pixels.data()), pixels.size()) ||
        file.peek() != std::char_traits<char>::eof()) return false;
    return startupSurfaceDigest(pixels.data(), pixels.size()) == checksum;
}

bool writeStartupSurface(const std::filesystem::path& path, const StartupDigest& key,
                         const std::vector<uint8_t>& pixels) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto temporary = path.string() + ".XXXXXX";
    const int fd = mkstemp(temporary.data());
    if (fd < 0) return false;
    FILE* file = fdopen(fd, "wb");
    bool okay = false;
    if (file) {
        const auto checksum = startupSurfaceDigest(pixels.data(), pixels.size());
        okay = std::fwrite(key.data(), 1, key.size(), file) == key.size() &&
            std::fwrite(checksum.data(), 1, checksum.size(), file) == checksum.size() &&
            std::fwrite(pixels.data(), 1, pixels.size(), file) == pixels.size();
        if (std::fclose(file) != 0) okay = false;
    } else close(fd);
    if (okay && std::rename(temporary.c_str(), path.c_str()) == 0) return true;
    unlink(temporary.c_str());
    return false;
}

static uint32_t convertGameSurface(const std::vector<uint32_t>& args,UploadMip mip) {
    const auto reference = [&]{
        uint32_t va=0;
        const auto module=guestModuleHandle("d3dx9_30.dll");
        if (!module || !guestModuleExport(module,"D3DXLoadSurfaceFromMemory",va))
            throw GuestStop("Surface conversion requires D3DXLoadSurfaceFromMemory");
        return callGuest(va,args);
    };
    const bool trace=std::getenv("FO2_D3DX_TRACE")!=nullptr;
    const auto report=[&](const char* route) {
        const auto dst=guestSurfaceInfo(args[0],mip);
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 D3DX","%s src=%x pitch=%u filter=%x dst=%x %ux%u upload=%s",
                        route,args[4],args[5],args[8],dst.format,dst.width,dst.height,mip.texture ? "mip" : "surface");
    };
    if (!args[1] && !args[2] && args[3] && !args[6] && !args[9] &&
        (args[4]==21 || args[4]==22) && (args[8]==2 || args[8]==5) &&
        memory->readable(args[7],16) && !read32(args[7]) && !read32(args[7]+4)) {
        const auto dst=guestSurfaceInfo(args[0],mip);
        const uint64_t span=dst.height ? uint64_t(dst.height-1)*args[5]+uint64_t(dst.width)*4 : 0;
        std::vector<uint8_t> pixels;
        if (dst.width==read32(args[7]+8) && dst.height==read32(args[7]+12) &&
            span && span<=UINT32_MAX-args[3] && memory->readable(args[3],span) &&
            fo2guest::packedSurface(dst,args[4],static_cast<const uint8_t*>(ptr(args[3],span)),span,args[5],pixels)) {
            if (std::getenv("FO2_VERIFY_PACKED_SURFACES")) {
                const auto status=reference();
                std::vector<uint8_t> actual(pixels.size());
                const bool read=!status && transferPackedSurface(args[0],mip,dst,actual,false);
                const bool equal=read && actual==pixels;
                if (!equal) {
                    const auto first=std::mismatch(actual.begin(),actual.end(),pixels.begin()).first;
                    const size_t index=first-actual.begin();
                    NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 D3DX","reference=%x read=%d offset=%zu expected=%u actual=%u",
                        status,read,index,index<pixels.size()?pixels[index]:0,index<actual.size()?actual[index]:0);
                }
                report(equal ? "matched" : "mismatch");
                return status;
            }
            if (transferPackedSurface(args[0],mip,dst,pixels,true)) {
                if (trace) report("native");
                return 0;
            }
        }
    }
    const auto dst=guestSurfaceInfo(args[0],mip);
    const bool resize=args[4]==fo2guest::blocks::bc3 && args[8]==0x80004 &&
        dst.width==2048 && (dst.format==fo2guest::blocks::bc3 || dst.format==fo2guest::blocks::bc1);
    const bool compress=args[4]==22 && args[8]==5 && dst.format==fo2guest::blocks::bc1 &&
        (dst.width==1024 || dst.width==2048);
    auto reject=[&] {
        report("unsupported");
        return 0x8876086cu;
    };
    if ((!resize && !compress) || args[1] || args[2] || !args[3] || args[6] || args[9] ||
        dst.width!=dst.height || !memory->readable(args[7],16) ||
        read32(args[7]) || read32(args[7]+4)) return reject();
    const auto width=read32(args[7]+8);
    if (width!=read32(args[7]+12) || width<dst.width || width>8192 || width%4 ||
        (compress && width!=dst.width) || args[5]!=width*4) return reject();
    const size_t count=size_t(width)*width*(resize ? 1 : 4);
    if (count>UINT32_MAX-args[3] || !memory->readable(args[3],count)) return reject();
    const auto* data=static_cast<const uint8_t*>(ptr(args[3],count));
    const auto dir=startupSurfaceCacheEnabled() ? startupSurfaceCacheDir() : std::filesystem::path{};
    static unsigned resized=0,packed=0;
    const unsigned index=resize ? ++resized : startupSurfaceSlots+(++packed);
    const bool cache=!dir.empty() && (resize ? resized<=startupSurfaceSlots : packed<=3);
    const auto path=dir/("native-"+std::to_string(index)+".dxt");
    StartupDigest key{};
    std::vector<uint8_t> pixels;
    const bool verify=std::getenv("FO2_VERIFY_STARTUP_SURFACE_CACHE")!=nullptr;
    bool hit=false;
    if (cache) {
        const auto digest=startupSurfaceDigest(data,count);
        const uint32_t metadata[]={1,width,args[4],args[8],dst.width,dst.format};
        std::array<uint8_t,sizeof digest+sizeof metadata> inputs{};
        std::memcpy(inputs.data(),digest.data(),sizeof digest);
        std::memcpy(inputs.data()+sizeof digest,metadata,sizeof metadata);
        key=startupSurfaceDigest(inputs.data(),inputs.size());
        pixels.resize(size_t(dst.width)*dst.height/(dst.format==fo2guest::blocks::bc1 ? 2 : 1));
        hit=readStartupSurface(path,key,pixels);
    }
    if (!hit || verify) {
        std::vector<uint8_t> converted;
        if (!fo2guest::blocks::convert(data,count,width,dst.width,resize,dst.format,converted)) return reject();
        if (hit && pixels!=converted) throw GuestStop("Native surface cache mismatch");
        pixels=std::move(converted);
        if (cache && !hit) writeStartupSurface(path,key,pixels);
    }
    if (!uploadStartupBlocks(args[0],mip,dst.format,pixels)) return reject();
    if (trace) report(hit ? "native-cache" : "native-blocks");
    return 0;
}

void loadGameSurface() {
    std::vector<uint32_t> args(10);
    for (unsigned i=0;i<args.size();++i) args[i]=arg(i);
    ret(convertGameSurface(args,{}),10);
}
