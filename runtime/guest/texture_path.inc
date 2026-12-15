// The named-texture constructor still negotiates device size and creates
// the game resource. A complete FAC1 chain needs no guest file or lock.
extern "C" void* fo2_texture_open(uint32_t name,uint32_t desc) {
    if (!rt::enabled || !name || !desc) return nullptr;
    auto* path=static_cast<const char*>(pointer(name));
    const auto length=strnlen(path,260);
    if (!length || length==260) return nullptr;
    auto chain=fo2content::readTexturePath(fo2content::assets(),std::string(path,length));
    if (!chain) return nullptr;
    if (fo2content::verify()) {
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
    return new fo2content::TextureChain(std::move(*chain));
}

extern "C" void fo2_texture_finish(void* token,uint32_t handle) {
    std::unique_ptr<fo2content::TextureChain> chain(static_cast<fo2content::TextureChain*>(token));
    if (!handle) return; // device creation failed
    auto* obj=rt::cachedObject(handle);
    auto shadow=obj ? obj->compressed.texture : nullptr;
    if (!shadow || !obj->pixels.storage || shadow->faces!=1 || shadow->mode()!=chain->mode)
        throw std::runtime_error("Unexpected FAC1 texture target");
    size_t base=0;
    while (base<chain->levels.size() && (std::max(1u,chain->width>>base)!=shadow->width ||
           std::max(1u,chain->height>>base)!=shadow->height)) ++base;
    if (base+shadow->levels>chain->levels.size())
        throw std::runtime_error("Unexpected FAC1 texture extent");
    for (unsigned i=0;i<shadow->levels;++i) {
        auto& level=chain->levels[base+i];
        rt::Cmd cmd{};
        cmd.op=rt::OpTexUpload;
        cmd.a[0]=i;
        cmd.a[1]=uint32_t(level.blocks.size());
        cmd.p0=rt::copyData(level.blocks.data(),level.blocks.size());
        rt::prepareDecode(cmd,obj->pixels,shadow,false);
        static_cast<rt::DecodeJob*>(cmd.obj2)->pixels=std::move(level.pixels);
        rt::texTouched.insert((uint64_t(handle)<<32)|i);
        rt::push(cmd);
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 CONTENT] rgba %ux%u mode=%u path=FTX1\n",
                         shadow->mipWidth(i),shadow->mipHeight(i),shadow->mode());
    }
}
