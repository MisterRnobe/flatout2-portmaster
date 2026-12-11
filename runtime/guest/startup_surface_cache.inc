// The first five full-size DXT5 conversions precede the first frame. Keep the
// compressed output of lifted D3DX verbatim and use the usual upload path.
constexpr unsigned startupSurfaceSlots = 5;
using StartupDigest = std::array<unsigned char, CC_SHA256_DIGEST_LENGTH>;
uint32_t liftedLoadSurface = 0;
StartupDigest startupSurfaceModuleDigest{};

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

void loadStartupSurface() {
    std::vector<uint32_t> args(10);
    for (unsigned i = 0; i < args.size(); ++i) args[i] = arg(i);
    const auto original = [&]{ return callGuest(liftedLoadSurface, args); };
    static unsigned slot = 0;
    constexpr uint32_t dxt5 = 0x35545844u;
    if (lastPresentMs.load(std::memory_order_relaxed) || slot >= startupSurfaceSlots ||
        args[1] || args[2] || args[4] != dxt5 || args[6] || args[8] != 0x80004 || args[9] ||
        !memory->readable(args[7], 16)) {
        ret(original(), 10);
        return;
    }
    const uint32_t width = read32(args[7]+8), height = read32(args[7]+12);
    if (read32(args[7]) || read32(args[7]+4) || width <= 2048 || width > 8192 ||
        height != width || (width % 4) || args[5] != width * 4 ||
        !memory->readable(args[3], size_t(args[5]) * (height / 4))) {
        ret(original(), 10);
        return;
    }
    const uint32_t format = startupSurfaceFormat(args[0]);
    const auto dir = startupSurfaceCacheDir();
    if (!format || dir.empty()) {
        ret(original(), 10);
        return;
    }
    const unsigned index = ++slot;
    const auto path = dir / (std::to_string(index) + ".dxt");
    const size_t inputBytes = size_t(width) * height;
    const auto source = startupSurfaceDigest(ptr(args[3], inputBytes), inputBytes);
    std::array<unsigned char, 2 * CC_SHA256_DIGEST_LENGTH + 6> inputs{};
    std::copy(source.begin(), source.end(), inputs.begin());
    std::copy(startupSurfaceModuleDigest.begin(), startupSurfaceModuleDigest.end(),
              inputs.begin() + source.size());
    inputs[inputs.size()-2] = static_cast<unsigned char>(g_fpu_cw);
    inputs.back() = static_cast<unsigned char>(g_fpu_cw >> 8);
    std::memcpy(inputs.data() + 2 * CC_SHA256_DIGEST_LENGTH, &format, sizeof format);
    const auto key = startupSurfaceDigest(inputs.data(), inputs.size());
    std::vector<uint8_t> pixels(2048u * 2048u / (format == 0x31545844u ? 2 : 1));
    const bool cached = readStartupSurface(path, key, pixels);
    const bool verify = std::getenv("FO2_VERIFY_STARTUP_SURFACE_CACHE") != nullptr;
    if (cached && !verify && transferStartupSurface(args[0], format, pixels.data(), true)) {
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 STARTUP CACHE","hit texture %u",index);
        ret(0, 10);
        return;
    }
    const uint32_t result = original();
    if (result == 0) {
        const auto expected = cached && verify ? pixels : std::vector<uint8_t>{};
        if (transferStartupSurface(args[0], format, pixels.data(), false)) {
            if (cached && verify) {
                const bool equal = pixels == expected;
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 STARTUP CACHE","texture %u reference %s",
                                index,equal?"matched":"mismatch");
            }
            if (writeStartupSurface(path, key, pixels))
                NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 STARTUP CACHE","stored texture %u",index);
        }
    }
    ret(result, 10);
}
