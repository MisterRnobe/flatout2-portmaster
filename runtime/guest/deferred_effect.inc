// Only the layout name is borrowed by the engine. Prepared programs and
// live GPU bindings belong to the registry until the wrapper is released.
struct GameMaterial {
    std::unique_ptr<fo2render::MaterialBindings,decltype(&fo2ReleaseMaterialBindings)>
        bindings{nullptr,fo2ReleaseMaterialBindings};
    uint8_t textures=0;
    bool active=false;
    fo2render::MaterialTextures bound{};
    fo2guest::PackedPrograms programs;
    fo2scene::GroupProgram program=fo2scene::GroupProgram::Unknown;
};
static std::map<uint32_t,GameMaterial> gameMaterials;

#include "packed_material.inc"

static uint32_t installGameMaterial(fo2scene::GroupProgram program,fo2guest::MaterialRecord record) {
    // The guest allocation holds a zero key word and the terminated stream
    // format. No technique, dispatch table or parameter objects are needed.
    const auto size=record.format.size()+1;
    const auto key=allocate(4+size);
    write32(key,0);
    std::memcpy(ptr(key+4,size),record.format.c_str(),size);
    auto& material=gameMaterials.try_emplace(key).first->second;
    material.textures=record.mask;
    material.program=program;
    material.programs=std::move(record.programs);
    if (record.technique==2 && std::getenv("FO2_VERIFY_MATERIALS")) {
        preparePackedMaterial(key,material);
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 PROGRAMS","Box4 shader verified");
    }
    return key;
}

extern "C" uint32_t fo2_describe_material(uint32_t key,uint32_t wrapper) {
    const auto mask=gameMaterials.at(key).textures;
    write32(wrapper+0x50,mask);
    for (unsigned i=0;i<4;++i) write32(wrapper+0x58+4*i,0);
    for (unsigned i=0;i<7;++i)
        write32(wrapper+0x68+4*i,(mask&(1u<<i)) ? fo2guest::MaterialLayout::parameterName(i) : 0);
    return key+4;
}

extern "C" void fo2_suspend_material(uint32_t key) {
    auto& material=gameMaterials.at(key);
    if (material.active) fo2_restore_material(key);
    releasePackedMaterial(material);
}

extern "C" void fo2_release_material(uint32_t key) {
    if (!key) return;
    fo2_suspend_material(key);
    gameMaterials.erase(key);
    heaps->free(GuestHeaps::process,key);
}
