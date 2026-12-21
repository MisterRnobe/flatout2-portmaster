// The named-texture constructor still negotiates device size and creates
// the game resource. A complete FAC1 chain needs no guest file or lock.
extern "C" void* fo2_texture_open(uint32_t name,uint32_t desc) {
    if (!SessionQueue::running() || !name || !desc) return nullptr;
    auto* path=static_cast<const char*>(pointer(name));
    const auto length=strnlen(path,260);
    if (!length || length==260) return nullptr;
    auto chain=fo2content::readTexturePath(fo2content::assets(),std::string(path,length));
    if (!chain) {
        // Probe only the preferred variant. A missing or invalid chain returns
        // to the original DDS loader, which can decode to RGBA on any backend.
        const auto route=ImageQueue::path();
        if (route==fo2render::TexturePath::BC)
            chain=fo2content::readFontAtlas(fo2content::assets(),std::string(path,length));
        if (!chain && route!=fo2render::TexturePath::RGBA)
            chain=fo2content::readBlockPath(fo2content::assets(),std::string(path,length),
                    std::getenv("FO2_ASSET_ROOT"),route==fo2render::TexturePath::ASTC4x4);
    }
    if (!chain) {
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 TEXTURE MISS] %.*s\n",int(length),path);
        return nullptr;
    }
    if (fo2content::verify() && !chain->levels.front().pixels.empty()) {
        auto w=chain->width,h=chain->height;
        for (const auto& level:chain->levels) {
            if (decodeDXT(chain->mode,w,h,level.blocks.data(),level.blocks.size())!=level.pixels)
                throw std::runtime_error("Cooked texture mismatch");
            w=std::max(1u,w/2);
            h=std::max(1u,h/2);
        }
    }
    // Only the dimensions, mip count, pixel format and cube bit are
    // consumed by the device setup between 5AF159 and 5AF237.
    std::memset(pointer(desc),0,124);
    write(desc+8,chain->height);
    write(desc+12,chain->width);
    write(desc+24,uint32_t(chain->levels.size()));
    write(desc+76,4);
    write(desc+80,0x30545844u+(chain->mode<<24));
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 TEXTURE PATH] %s levels=%zu\n",path,chain->levels.size());
    pendingBlockChain=chain->levels.front().pixels.empty();
    return new fo2content::TextureChain(std::move(*chain));
}

extern "C" void fo2_texture_finish(void* token,uint32_t handle) {
    std::unique_ptr<fo2content::TextureChain> chain(static_cast<fo2content::TextureChain*>(token));
    pendingBlockChain=false;
    if (!handle) return; // device creation failed
    auto shadow=ImageQueue::shadow(handle);
    if (!shadow || shadow->faces!=1 || shadow->mode()!=chain->mode)
        throw std::runtime_error("Unexpected FAC1 texture target");
    size_t base=0;
    while (base<chain->levels.size() && (std::max(1u,chain->width>>base)!=shadow->width ||
           std::max(1u,chain->height>>base)!=shadow->height)) ++base;
    if (base+shadow->levels>chain->levels.size())
        throw std::runtime_error("Unexpected FAC1 texture extent");
    if (chain->levels.front().pixels.empty()) {
        fo2guest::Levels levels,astc;
        for (unsigned i=0;i<shadow->levels;++i) {
            auto& blocks=chain->levels[base+i].blocks;
            if (blocks.size()!=size_t(shadow->pitch(i))*((shadow->mipHeight(i)+3)/4))
                throw std::runtime_error("Invalid BC mip extent");
            levels.push_back(std::move(blocks));
            if (!chain->astc.empty()) astc.push_back(std::move(chain->astc.at(base+i)));
        }
        ImageQueue::blocks(handle,std::move(levels),std::move(astc));
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 %s] %ux%u mode=%u levels=%u path=%s\n",
                         chain->astc.empty() ? "BC" : "ASTC",shadow->width,shadow->height,shadow->mode(),shadow->levels,
                         chain->fontAtlas ? "FAT1" : "FTX2");
        return;
    }
    for (unsigned i=0;i<shadow->levels;++i) {
        auto& level=chain->levels[base+i];
        ImageQueue::rgba(handle,i,level.blocks,std::move(level.pixels));
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 CONTENT] rgba %ux%u mode=%u path=FTX1\n",
                         shadow->mipWidth(i),shadow->mipHeight(i),shadow->mode());
    }
}
