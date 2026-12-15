// The guest wrapper calls the same small loader interface, but a resolved
// program pair never needs a guest effect, technique or parameter object.
static void releasePackedMaterial(GameMaterial& material) {
    auto& effect=material.effect;
    for (auto& texture:material.bound) {
        packedReference(texture,true);
        texture=0;
    }
    material.bindings.reset();
    packedReference(effect.vertex.program,true);
    packedReference(effect.pixel.program,true);
    effect.vertex={};
    effect.pixel={};
    material.active=false;
}

static void preparePackedMaterial(uint32_t proxy,GameMaterial& material) {
    auto& effect=material.effect;
    if (effect.vertex.linked) return;
    const auto& programs=material.programs;
    const auto vs=programs.nullVertex ? 0u : fo2CreatePackedShader(true,programs.vertex);
    const auto ps=fo2CreatePackedShader(false,programs.pixel);
    if ((!vs && !programs.nullVertex) || !ps) {
        packedReference(vs,true);
        packedReference(ps,true);
        throw GuestStop("Cannot create packed shader pair");
    }
    effect.link(true,vs);
    effect.link(false,ps);
    if (programs.textures) material.bindings.reset(backendCreateMaterialBindings(programs.textures));
    if (std::getenv("FO2_D3DX_TRACE"))
        NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 PROGRAMS","native object=%x textures=%u",proxy,programs.textures);
}

// The lifted game has already resolved texture objects to device handles.
// Keep the references independently of the wrapper cache (also after reset).
extern "C" void fo2_material_textures(uint32_t proxy,uint32_t t0,uint32_t t1,uint32_t t2,uint32_t t3) {
    auto& material=gameMaterials.at(proxy);
    const uint32_t values[]={t0,t1,t2,t3};
    for (unsigned i=0;i<4;++i) {
        auto& current=material.bound[i];
        if (!(material.textures&(1u<<i)) || values[i]==current) continue;
        packedReference(values[i],false);
        packedReference(current,true);
        current=values[i];
    }
}

// Capture at the original wrapper boundary. Game constants can change
// before the first draw, so submitting the writes here would be too early.
extern "C" void fo2_capture_material(uint32_t proxy) {
    auto& material=gameMaterials.at(proxy);
    if (material.active) throw GuestStop("Overlapping material capture "+hex(proxy));
    preparePackedMaterial(proxy,material);
    if (material.bindings)
        fo2MaterialBindings(material.device,material.bindings.get(),material.programs.textures,false);
    material.active=true;
}

extern "C" void fo2_bind_material(uint32_t proxy,uint32_t pass) {
    auto& material=gameMaterials.at(proxy);
    if (!material.active || pass) throw GuestStop("Invalid material selection "+hex(proxy));
    fo2BindPackedMaterial(material.device,material.programs,material.bound,
                          material.effect.vertex.program,material.effect.pixel.program);
    static const bool trace=std::getenv("FO2_D3DX_TRACE")!=nullptr;
    if (trace) {
        static thread_local uint64_t count=0;
        if (++count==1 || count%10000==0)
            NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"FO2 PROGRAMS","direct binds=%llu",(unsigned long long)count);
    }
}

extern "C" void fo2_restore_material(uint32_t proxy) {
    auto& material=gameMaterials.at(proxy);
    if (!material.active) throw GuestStop("Inactive material restore "+hex(proxy));
    if (material.bindings)
        fo2MaterialBindings(material.device,material.bindings.get(),material.programs.textures,true);
    material.active=false;
}
