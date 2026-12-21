struct ResourceLock {void* native;uint32_t guest,size,pitch,rowBytes,rows,flags;CompressedView compressed{};input::Region rectangle{};uint32_t nativePitch{};std::unique_ptr<fo2render::MappedPixels> mapping;};
std::map<uint64_t,ResourceLock> resourceLocks;
uint64_t lockKey(uint32_t object,uint32_t subresource){return (uint64_t(object)<<32)|subresource;}
// A final release with an open mapping must go through the render
// worker. Abandon the mapping there before the guest address can recur.
bool hasGuestMapping(uint32_t address) {
    if (resourceLocks.empty()) return false;
    auto it=resourceLocks.lower_bound(lockKey(address,0));
    return it!=resourceLocks.end() && (it->first>>32)==address;
}
void abandonGuestMappings(uint32_t address) {
    auto it=resourceLocks.lower_bound(lockKey(address,0));
    while (it!=resourceLocks.end() && (it->first>>32)==address) {
        freeGuest(it->second.guest);
        it=resourceLocks.erase(it);
    }
}
uint32_t rowBytes(uint32_t format,uint32_t width){
    switch(format){
    case keys::format::DXT1:return ((width+3)/4)*8;
    case keys::format::DXT2:case keys::format::DXT3:case keys::format::DXT4:case keys::format::DXT5:return ((width+3)/4)*16;
    case keys::format::R8G8B8:return width*3;
    case keys::format::A8:case keys::format::L8:case keys::format::P8:return width;
    case keys::format::R5G6B5:case keys::format::X1R5G5B5:case keys::format::A1R5G5B5:case keys::format::A4R4G4B4:
    case keys::format::X4R4G4B4:case keys::format::A8L8:case keys::format::L16:case keys::format::R16F:case keys::format::V8U8:return width*2;
    case keys::format::A8R8G8B8:case keys::format::X8R8G8B8:case keys::format::A8B8G8R8:case keys::format::X8B8G8R8:
    case keys::format::A2R10G10B10:case keys::format::A2B10G10R10:case keys::format::G16R16:case keys::format::R32F:
    case keys::format::G16R16F:case keys::format::Q8W8V8U8:case keys::format::V16U16:return width*4;
    case keys::format::A16B16G16R16:case keys::format::A16B16G16R16F:case keys::format::G32R32F:return width*8;
    case keys::format::A32B32G32R32F:return width*16;
    default:throw std::runtime_error("graphics lock pixel format pending: "+std::to_string(format));
    }
}
bool blockCompressed(uint32_t format){return format>=keys::format::DXT1&&format<=keys::format::DXT5;}
int32_t lockPixels(uint32_t address,uint32_t subresource,const input::SurfaceRecord& desc,
                   const fo2render::PixelAccess& native,const input::Region* rect,uint32_t flags,uint32_t output){
    uint32_t width=rect?rect->right-rect->left:desc.Width,height=rect?rect->bottom-rect->top:desc.Height;
    auto view=compressionView(address);
    if(view.texture){
        if(subresource){view.level=subresource%32;view.face=subresource/32;}
        auto& texture=*view.texture;uint32_t fullWidth=texture.mipWidth(view.level),fullHeight=texture.mipHeight(view.level);
        input::Region region=rect?*rect:input::Region{0,0,static_cast<int32_t>(fullWidth),static_cast<int32_t>(fullHeight)};
        if(region.left<0||region.top<0||region.right>static_cast<int32_t>(fullWidth)||region.bottom>static_cast<int32_t>(fullHeight)||region.right<=region.left||region.bottom<=region.top)
            throw std::runtime_error("Invalid compressed lock rectangle");
        if((region.left%4)||(region.top%4)||(region.right%4&&region.right!=static_cast<int32_t>(fullWidth))||(region.bottom%4&&region.bottom!=static_cast<int32_t>(fullHeight)))
            throw std::runtime_error("Compressed lock rectangle must follow block boundaries");
        if(native.pitch<=0||static_cast<uint32_t>(native.pitch)<static_cast<uint32_t>(region.right-region.left)*4)throw std::runtime_error("Invalid decoded texture pitch");
        uint32_t pitch=texture.pitch(view.level),rows=(region.bottom-region.top+3)/4,bytes=((region.right-region.left+3)/4)*texture.blockBytes();
        uint32_t temporary=allocateGuest(pitch*rows),offset=(region.top/4)*pitch+(region.left/4)*texture.blockBytes();auto& raw=texture.bytes(view.face,view.level);
        if(!(flags&keys::lock::DISCARD))for(uint32_t row=0;row<rows;++row)std::memcpy(static_cast<uint8_t*>(pointer(temporary))+row*pitch,raw.data()+offset+row*pitch,bytes);
        resourceLocks.emplace(lockKey(address,subresource),ResourceLock{native.bytes,temporary,pitch*rows,pitch,bytes,rows,flags,view,region,static_cast<uint32_t>(native.pitch)});
        write(output,pitch);write(output+4,temporary);return 0;
    }
    uint32_t rows=blockCompressed(desc.Format)?(height+3)/4:height,bytes=rowBytes(desc.Format,width);
    if(native.pitch<=0||static_cast<uint32_t>(native.pitch)<bytes||!rows)throw std::runtime_error("Invalid graphics lock pitch");
    uint64_t size=uint64_t(native.pitch)*rows;if(size>0x7fffffff)throw std::runtime_error("graphics lock allocation too large");
    uint32_t temporary=allocateGuest(size);
    if(!(flags&keys::lock::DISCARD))for(uint32_t row=0;row<rows;++row)std::memcpy(static_cast<uint8_t*>(pointer(temporary))+row*native.pitch,static_cast<const uint8_t*>(native.bytes)+row*native.pitch,bytes);
    resourceLocks.emplace(lockKey(address,subresource),ResourceLock{native.bytes,temporary,static_cast<uint32_t>(size),static_cast<uint32_t>(native.pitch),bytes,rows,flags});
    write(output,native.pitch);write(output+4,temporary);return 0;
}
void copyLockBack(uint32_t address,uint32_t subresource){
    auto lock=resourceLocks.find(lockKey(address,subresource));if(lock==resourceLocks.end())throw std::runtime_error("graphics unlock without guest lock");
    auto& data=lock->second;if(!(data.flags&keys::lock::READONLY))for(uint32_t row=0;row<data.rows;++row)
        if(!data.compressed.texture)std::memcpy(static_cast<uint8_t*>(data.native)+row*data.pitch,static_cast<const uint8_t*>(pointer(data.guest))+row*data.pitch,data.rowBytes);
    if(data.compressed.texture&&!(data.flags&keys::lock::READONLY)){
        auto& texture=*data.compressed.texture;auto& raw=texture.bytes(data.compressed.face,data.compressed.level);
        uint32_t offset=(data.rectangle.top/4)*data.pitch+(data.rectangle.left/4)*texture.blockBytes();
        for(uint32_t row=0;row<data.rows;++row)std::memcpy(raw.data()+offset+row*data.pitch,static_cast<const uint8_t*>(pointer(data.guest))+row*data.pitch,data.rowBytes);
        uint32_t width=texture.mipWidth(data.compressed.level),height=texture.mipHeight(data.compressed.level);
        auto pixels=texturePixels(texture.mode(),width,height,raw.data(),raw.size());
        for(int32_t row=0;row<data.rectangle.bottom-data.rectangle.top;++row)
            std::memcpy(static_cast<uint8_t*>(data.native)+row*data.nativePitch,pixels.data()+((size_t(data.rectangle.top)+row)*width+data.rectangle.left)*4,(data.rectangle.right-data.rectangle.left)*4);
    }
}
int32_t finishPixels(uint32_t address,uint32_t subresource) {
    auto it=resourceLocks.find(lockKey(address,subresource));
    if (it==resourceLocks.end() || !it->second.mapping) return keys::status::INVALIDCALL;
    copyLockBack(address,subresource);
    const auto status=it->second.mapping->finish() ? 0 : keys::status::INVALIDCALL;
    freeGuest(it->second.guest);
    resourceLocks.erase(it);
    return status;
}
int32_t mapGuestPixels(uint32_t address,Kind kind,uint32_t face,uint32_t level,uint32_t output,
                       const input::Region* rect,uint32_t flags) {
    auto it=objects.find(address);
    if (!output || it==objects.end() || it->second.kind!=kind || level>=32 || face>=6)
        return keys::status::INVALIDCALL;
    const auto subresource=face*32+level;
    auto key=lockKey(address,subresource);
    if (resourceLocks.count(key)) return keys::status::INVALIDCALL;
    auto target=it->second.pixels;
    if (kind!=Kind::Surface) { target.level=level; target.face=face; }
    input::SurfaceRecord desc{};
    int32_t status=backendDescribe(target,&desc);
    if (input::failed(status)) return status;
    if (kind==Kind::Surface) {
        static const bool logLocks=[]{const char* startup=std::getenv("FO2_STARTUP_TRACE");return (std::getenv("FO2_LOCK_LOG")||std::getenv("AS2_LOCK_LOG"))||(startup&&startup[0]=='1');}();static uint32_t logged=0;
        if(logLocks&&logged<300&&++logged)NFS_RUNTIME_LOG(ANDROID_LOG_INFO,"NFSU2","[AS2 LOCK] surface %08x %ux%u fmt=%u flags=%x rect=%d,%d-%d,%d",address,desc.Width,desc.Height,unsigned(desc.Format),flags,
            rect?int(rect->left):-1,rect?int(rect->top):-1,rect?int(rect->right):-1,rect?int(rect->bottom):-1);
    }
    fo2render::PixelAccess lock{};
    fo2render::PixelRegion region{};
    if (rect) region={rect->left,rect->top,rect->right,rect->bottom};
    auto mapping=backendMapPixels(target,lock,rect ? &region : nullptr,!(flags&keys::lock::READONLY));
    if (!mapping) return keys::status::INVALIDCALL;
    status=lockPixels(address,subresource,desc,lock,rect,flags,output);
    if (input::succeeded(status)) resourceLocks.at(key).mapping=std::move(mapping);
    return status;
}
