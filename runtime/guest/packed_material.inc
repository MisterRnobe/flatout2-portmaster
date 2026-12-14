// The guest wrapper calls the same small loader interface, but a resolved
// program pair never needs a guest effect, technique or parameter object.
static constexpr uint32_t blockOffset=formatOffset+EffectLayout::formatCapacity;

static constexpr uint32_t rowOffset=blockOffset+4;

static void packedReference(uint32_t handle,bool release) {
    if (!handle || fo2ResourceRef(handle,release)) return;
    const auto kind=fo2_descriptor_kind(read32(handle));
    callGuest(fo2_method_token(kind,release ? 2 : 1),{handle});
}

static void packedCommand(unsigned method,std::initializer_list<uint32_t> args) {
    const bool block=method==4 || method==5 || method==60 || method==61;
    if (block ? fo2QueueBlock(method,args.begin()) : fo2QueueState(method,args.begin())) return;
    // Recording and synchronous diagnostics can disable the direct queue.
    const auto kind=fo2_descriptor_kind(read32(*args.begin()));
    if (callGuest(fo2_method_token(kind,method),args))
        throw GuestStop("Packed material command failed "+std::to_string(method));
}

static void releasePackedMaterial(GameMaterial& material) {
    auto& effect=material.effect;
    for (auto& texture:material.bound) {
        packedReference(texture,true);
        texture=0;
    }
    packedReference(material.block,true);
    packedReference(effect.vertex.program,true);
    packedReference(effect.pixel.program,true);
    effect.vertex={};
    effect.pixel={};
    material.block=0;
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
    // The PC Begin sites use flag 2 (leave shaders bound). The selected
    // state blocks overlap on textures. One snapshot covers their union.
    const auto device=material.device;
    if (programs.textures) {
        packedCommand(60,{device});
        for (unsigned i=0;i<programs.textures;++i) {
            packedCommand(65,{device,i,0});
            for (unsigned key=1;key<=12;++key) packedCommand(69,{device,i,key,0});
        }
        packedCommand(61,{device,proxy+blockOffset});
        material.block=read32(proxy+blockOffset);
    }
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
    if (material.block) packedCommand(4,{material.block});
    material.active=true;
}

extern "C" void fo2_bind_material(uint32_t proxy,uint32_t pass) {
    auto& material=gameMaterials.at(proxy);
    if (!material.active || pass) throw GuestStop("Invalid material selection "+hex(proxy));
    const auto device=material.device;
    const auto& effect=material.effect;
    using W=fo2guest::PackedPrograms::Write;
    for (const auto& w:material.programs.writes) {
        switch (w.kind) {
        case W::Texture: packedCommand(65,{device,w.slot,material.bound[w.value]}); break;
        case W::Sampler: packedCommand(69,{device,w.slot,w.key,w.value}); break;
        case W::VertexRow: case W::PixelRow:
            // The queue copies each row before the next write. The
            // synchronous device path uses the same guest scratch row.
            std::memcpy(ptr(proxy+rowOffset,16),w.row.data(),16);
            packedCommand(w.kind==W::VertexRow ? 94 : 109,{device,w.slot,proxy+rowOffset,1});
            break;
        }
    }
    packedCommand(92,{device,effect.vertex.program});
    packedCommand(107,{device,effect.pixel.program});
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
    if (material.block) packedCommand(5,{material.block});
    material.active=false;
}
