// The compiler and the runtime use the same lifted d3dx9_30 image. Only
// serialized FX bytecode may cross processes, never live device objects.
using EffectBytes=std::vector<uint8_t>;
constexpr uint32_t fxMagic=0xfeff0901u;
constexpr uint32_t fxLimit=1024u*1024u;

static EffectBytes compileGameEffect(uint32_t source,uint32_t length) {
    struct Scratch {
        bool previous=GuestHeaps::zeroScratch;
        Scratch() { GuestHeaps::zeroScratch=true; }
        ~Scratch() { GuestHeaps::zeroScratch=previous; }
    } scratch;
    uint32_t create=0;
    if (!guestModuleExport(guestModuleHandle("d3dx9_30.dll"),"D3DXCreateEffectCompiler",create))
        throw GuestStop("No effect compiler export");
    const auto out=allocate(12);
    std::memset(ptr(out,12),0,12);
    auto release=[](uint32_t object) {
        if (object) callGuest(read32(read32(object)+8),{object});
    };
    auto status=callGuest(create,{source,length,0,0,0,out,out+4});
    const auto compiler=read32(out);
    release(read32(out+4));
    write32(out+4,0);
    // Same CompileEffect slot and flags as the game's call at 00AE9F04.
    if (!status && compiler)
        status=callGuest(read32(read32(compiler)+0xec),{compiler,0,out+8,out+4});
    const auto buffer=read32(out+8);
    EffectBytes bytes;
    if (!status && buffer) {
        const auto data=callGuest(read32(read32(buffer)+12),{buffer});
        const auto size=callGuest(read32(read32(buffer)+16),{buffer});
        if (size>=8 && size<=fxLimit && read32(data)==fxMagic) {
            const auto* begin=static_cast<const uint8_t*>(ptr(data,size));
            bytes.assign(begin,begin+size);
        }
    }
    release(buffer);
    release(read32(out+4));
    release(compiler);
    heaps->free(GuestHeaps::process,out);
    return bytes;
}

static std::string effectKey(const StartupDigest& source) {
    char key[65]{};
    for (size_t i=0;i<source.size();++i) std::snprintf(key+2*i,3,"%02x",source[i]);
    return key;
}

static void buildGameEffects(const std::filesystem::path& dir) {
    for (const auto& entry:std::filesystem::directory_iterator(dir)) {
        const auto& path=entry.path();
        if (path.extension()!=".fx") continue;
        const auto size=entry.file_size();
        if (!size || size>fxLimit) throw GuestStop("Invalid FX source size");
        const auto source=allocate(size+1);
        std::ifstream input(path,std::ios::binary);
        auto* data=static_cast<char*>(ptr(source,size+1));
        if (!input.read(data,size)) throw GuestStop("Cannot read effect source");
        data[size]=0;

        const std::string_view text(data,size);
        const auto key=effectKey(startupSurfaceDigest(data,size));
        if (!fo2guest::knownEffectLayout(key) && key!=fo2guest::MaterialLayout::postProcess &&
            fo2scene::materialProgram(key)==fo2scene::GroupProgram::Unknown) {
            heaps->free(GuestHeaps::process,source);
            continue;
        }
        const auto bytes=compileGameEffect(source,uint32_t(size));
        const auto record=fo2guest::MaterialRecord::build(key,text,bytes,
            bytes.empty() ? "" : effectKey(startupSurfaceDigest(bytes.data(),bytes.size()))).encode();
        heaps->free(GuestHeaps::process,source);
        if (!record.empty()) {
            if (fo2guest::MaterialRecord::read(record).encode()!=record)
                throw GuestStop("Material round trip failed "+key);
            std::ofstream material(path.string()+".mat",std::ios::binary);
            material.write(reinterpret_cast<const char*>(record.data()),record.size());
            material.close();
            if (!material) throw GuestStop("Cannot write prepared material");
        } else throw GuestStop("Cannot prepare known material "+key);
    }
}

using EffectPack=std::map<StartupDigest,EffectBytes>;
static EffectPack loadMaterialPack(const char* path) {
    if (!path || !*path) return {};
    std::ifstream file(path,std::ios::binary);
    uint32_t magic=0,count=0;
    auto read=[&](auto& value){return bool(file.read(reinterpret_cast<char*>(&value),sizeof value));};
    StartupDigest module{};
    if (!read(magic) || magic!=0x31544d46u || !read(count) || count>256 ||
        !read(module) || module!=StartupDigest{}) return {};
    EffectPack result;
    size_t total=0;
    for (uint32_t i=0;i<count;++i) {
        StartupDigest source{},checksum{};
        uint32_t size=0;
        if (!read(source) || !read(checksum) || !read(size) || size<8 || size>fxLimit ||
            (total+=size)>16*fxLimit) return {};
        EffectBytes bytes(size);
        if (!file.read(reinterpret_cast<char*>(bytes.data()),size) ||
            startupSurfaceDigest(bytes.data(),size)!=checksum ||
            !result.emplace(source,std::move(bytes)).second) return {};
    }
    if (file.peek()!=std::char_traits<char>::eof()) return {};
    return result;
}

#include "deferred_effect.inc"

// The imported name is part of the game ABI. No D3DX effect is constructed.
static void createGameEffect() {
    const auto device=arg(0),text=arg(1),length=arg(2),out=arg(7),errors=arg(8);
    if (!out || !memory->writable(out,4) || (errors && !memory->writable(errors,4)))
        return ret(0x8876086c,9);
    write32(out,0);
    if (errors) write32(errors,0);
    if (!materialTable || !device || arg(3) || arg(4) || arg(5) || arg(6) ||
        !length || length>fxLimit || !memory->readable(text,length))
        return ret(0x8876086c,9);

    static const auto records=loadMaterialPack(std::getenv("FO2_MATERIAL_PACK"));
    if (records.empty())
        throw GuestStop("Missing or invalid fo2-materials.bin. Run scripts/prepare_effects.py with the player and game directory.");
    const auto source=startupSurfaceDigest(ptr(text,length),length);
    const auto it=records.find(source);
    if (it==records.end()) {
        NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"FO2 FX","unavailable source=%u sha256=%s",length,effectKey(source).c_str());
        return ret(0x8876086c,9);
    }
    auto record=fo2guest::MaterialRecord::read(it->second);
    const auto key=effectKey(source);
    if (!record.programs || (record.technique==2)!=(key==fo2guest::MaterialLayout::postProcess))
        throw GuestStop("Invalid prepared material "+key);
    const auto program=fo2scene::materialProgram(key);
    const auto proxy=installGameMaterial(device,program,std::move(record));
    write32(out,proxy);
    if (std::getenv("FO2_D3DX_TRACE"))
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 FX","source=%u program=%u object=%x prepared=1",length,unsigned(program),proxy);
    ret(0,9);
}
