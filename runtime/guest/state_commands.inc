#if defined(NFS_R36S)
void fo2render::submitTransform(Fo2TransformSlot slot,const TransformMatrix& matrix) {
    static constexpr uint32_t keys[] = {
        keys::transform::WORLD,keys::transform::VIEW,keys::transform::PROJECTION,keys::transform::TEXTURE0,keys::transform::TEXTURE0+1
    };
    if (unsigned(slot)>=std::size(keys) || !rt::commandContext || !rt::queue ||
        !rt::queueTransform(rt::commandContext,keys[slot],matrix))
        throw std::runtime_error("Transform submission rejected");
    ++rt::stateStats.matrices;
}

void fo2render::submitViewport(const Viewport& view) {
    if (!rt::commandContext || !rt::queue || !rt::queueViewport(rt::commandContext,view))
        throw std::runtime_error("Viewport submission rejected");
    ++rt::stateStats.viewports;
}

void fo2render::submitSurfaceMaterial(const SurfaceMaterial& material) {
    if (!rt::commandContext || !rt::queue || !rt::queueSurfaceMaterial(rt::commandContext,material))
        throw std::runtime_error("Surface material submission rejected");
    ++rt::stateStats.materials;
}

void fo2render::submitRaster(Fo2RasterProperty property,uint32_t value) {
    // Match Fo2RasterProperty order. Fixed-function fields with no local
    // SDK alias still need their original state indices for readback.
    static constexpr uint32_t keys[] = {
        keys::raster::ZENABLE,keys::raster::FILLMODE,9,keys::raster::ZWRITEENABLE,keys::raster::ALPHATESTENABLE,
        keys::raster::SRCBLEND,keys::raster::DESTBLEND,keys::raster::CULLMODE,keys::raster::ZFUNC,keys::raster::ALPHAREF,
        keys::raster::ALPHAFUNC,26,keys::raster::ALPHABLENDENABLE,keys::raster::SPECULARENABLE,
        keys::raster::TEXTUREFACTOR,136,137,139,142,143,145,146,147,148,
        keys::raster::SLOPESCALEDEPTHBIAS,keys::raster::DEPTHBIAS
    };
    static_assert(std::size(keys)==FO2_RASTER_COUNT);
    if (!rt::commandContext || !rt::queue || unsigned(property)>=std::size(keys))
        throw std::runtime_error("Invalid native raster submission");
    if (!rt::shadow) rt::forgetShadow();
    if (!rt::submitBinding({StateField::Raster,0,keys[property],value},0,rt::commandContext,true))
        throw std::runtime_error("Raster update rejected");
    ++rt::stateStats.raster;
}

void fo2render::resetTextureStages() {
    if (!rt::commandContext || !rt::queue)
        throw std::runtime_error("Texture stage reset requires a frame context");
    for (uint32_t slot=0;slot<4;++slot) {
        auto write=[slot](uint32_t key,uint32_t value) {
            if (!rt::publishState({StateField::TextureStage,slot,key,value},rt::commandContext))
                throw std::runtime_error("Texture stage update rejected");
            ++rt::stateStats.pipeline;
        };
        const auto op=slot ? keys::operation::DISABLE : keys::operation::MODULATE;
        const auto input=slot ? keys::argument::CURRENT : keys::argument::DIFFUSE;
        write(keys::stage::TEXCOORDINDEX,slot);
        // Keep the original recording order on the last two stages.
        if (slot>=2) write(keys::stage::COLORARG1,keys::argument::TEXTURE);
        write(keys::stage::COLOROP,op);
        if (slot<2) write(keys::stage::COLORARG1,keys::argument::TEXTURE);
        write(keys::stage::COLORARG2,input);
        write(keys::stage::ALPHAOP,op);
        write(keys::stage::ALPHAARG1,keys::argument::TEXTURE);
        write(keys::stage::ALPHAARG2,input);
    }
    ++rt::stateStats.stageResets;
}

void fo2render::submitSampler(uint32_t slot,Fo2SamplerProperty property,uint32_t value) {
    // Match the native material sampling keys and preserve exact query values.
    static constexpr uint32_t keys[] = {
        keys::sampler::ADDRESSU,keys::sampler::ADDRESSV,keys::sampler::ADDRESSW,
        keys::sampler::MAGFILTER,keys::sampler::MINFILTER,keys::sampler::MIPFILTER,keys::sampler::MAXANISOTROPY
    };
    if (!rt::commandContext || !rt::queue || slot>=16 || unsigned(property)>=std::size(keys))
        throw std::runtime_error("Invalid native sampler submission");
    if (!rt::shadow) rt::forgetShadow();
    if (!rt::submitBinding({StateField::Sampler,slot,keys[property],value},0,rt::commandContext,true))
        throw std::runtime_error("Sampler update rejected");
    ++rt::stateStats.samplers;
}

void fo2render::submitFrameClear(const ClearRegion& region) {
    if (!rt::enabled || !rt::commandContext || !rt::queueClear(rt::commandContext,region,nullptr))
        throw std::runtime_error("Full clear requires an active frame context");
}

#endif
