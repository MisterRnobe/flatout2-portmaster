// Only GPU resources are deferred. The game sees a small loader interface
// and all state belongs to this material for the lifetime of the proxy.
struct GameMaterial {
    uint32_t device=0;
    std::unique_ptr<fo2render::MaterialBindings,decltype(&fo2ReleaseMaterialBindings)>
        bindings{nullptr,fo2ReleaseMaterialBindings};
    uint8_t textures=0;
    bool active=false;
    std::array<uint32_t,4> bound{};
    fo2guest::PackedPrograms programs;
    fo2scene::GroupProgram program=fo2scene::GroupProgram::Unknown;
    uint32_t vertex=0,pixel=0;
};
static std::map<uint32_t,GameMaterial> gameMaterials;
static uint32_t materialTable=0;
using EffectLayout=fo2guest::MaterialLayout;
static constexpr uint32_t techniqueOffset=4,formatOffset=20;

#include "packed_material.inc"

template<unsigned Offset>
static void materialMethod() {
    const auto proxy=arg(0);
    auto& pending=gameMaterials.at(proxy);
    if constexpr (Offset==0xf4) { // FindNextValidTechnique
        write32(arg(2),proxy+techniqueOffset);
        ret(0,3);
    } else if constexpr (Offset==0xe8) { // SetTechnique
        ret(arg(1)==proxy+techniqueOffset ? 0 : 0x8876086cu,2);
    } else if constexpr (Offset==0x14) { // GetTechniqueDesc
        write32(arg(2),proxy+techniqueOffset);
        write32(arg(2)+4,1);
        write32(arg(2)+8,0);
        ret(0,3);
    } else if constexpr (Offset==0x24) { // GetParameterByName
        const auto name=arg(2);
        const bool present=!arg(1) && EffectLayout::hasTexture(pending.textures,name);
        ret(present ? name : 0,3);
    } else if constexpr (Offset==0xcc) { // GetString
        write32(arg(2),arg(1)==EffectLayout::formatName ? proxy+formatOffset : 0);
        ret(0,3);
    } else if constexpr (Offset==0x114 || Offset==0x118) {
        if (Offset==0x114) releasePackedMaterial(pending);
        ret(0,1);
    } else if constexpr (Offset==8) {
        releasePackedMaterial(pending);
        gameMaterials.erase(proxy);
        heaps->free(GuestHeaps::process,proxy);
        ret(0,1);
    } else {
        static_assert(Offset==8,"Unsupported material loader method");
    }
}

static void installMaterialMethods() {
    materialTable=allocate(0x11c);
    std::memset(ptr(materialTable,0x11c),0,0x11c);
    auto install=[](uint32_t offset,recomp_func_t fn) {
        write32(materialTable+offset,importBase+uint32_t(imports.size())*16);
        imports.push_back({"material!"+hex(offset),fn});
    };
    install(8,materialMethod<8>);
    install(0x14,materialMethod<0x14>);
    install(0x24,materialMethod<0x24>);
    install(0xcc,materialMethod<0xcc>);
    install(0xe8,materialMethod<0xe8>);
    install(0xf4,materialMethod<0xf4>);
    install(0x114,materialMethod<0x114>);
    install(0x118,materialMethod<0x118>);
}

static uint32_t installGameMaterial(uint32_t device,fo2scene::GroupProgram program,
                                    fo2guest::MaterialRecord record) {
    const auto proxy=allocate(formatOffset+EffectLayout::formatCapacity);
    write32(proxy,materialTable);
    const char* technique=record.technique==2 ? "PostProcess" : record.technique==1 ? "t0" : "T0";
    std::memcpy(ptr(proxy+techniqueOffset,16),technique,std::strlen(technique)+1);
    const size_t size=record.format.size()+1;
    std::memcpy(ptr(proxy+formatOffset,size),record.format.c_str(),size);
    auto& material=gameMaterials.try_emplace(proxy).first->second;
    material.device=device;
    material.textures=record.mask;
    material.program=program;
    material.programs=std::move(record.programs);
    if (record.technique==2 && std::getenv("FO2_VERIFY_MATERIALS")) {
        const auto& pixel=material.programs.pixel;
        const auto shader=fo2CreatePackedShader(false,pixel);
        const bool valid=shader && fo2ComparePackedShader(shader,false,pixel);
        packedReference(shader,true);
        if (!valid) throw GuestStop("Box4 shader round trip failed");
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 PROGRAMS","Box4 shader verified");
    }
    return proxy;
}
