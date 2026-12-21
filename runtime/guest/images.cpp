#include "image_queue.h"
#include "session_queue.h"
#include "content_texture.h"
#include "../content/block_path.h"
#include "depth_choice.h"
#include <cstdlib>
#include <cstring>
#include <stdexcept>

using fo2guest::ImageQueue;
using fo2guest::SessionQueue;
namespace {
constexpr uint32_t invalidCall=0x8876086cu,notAvailable=0x8876086au;
thread_local bool pendingBlockChain=false;
void* pointer(uint32_t address) {
    return address ? static_cast<uint8_t*>(fo2guest::session::guestBase)+address : nullptr;
}
void write(uint32_t address,uint32_t value) {
    std::memcpy(pointer(address),&value,sizeof(value));
}
}
#ifdef FO2_PACKED_ASSETS
#include "texture_path.inc"
#endif

extern "C" Fo2CopyResult fo2_copy_color_to_mip(uint32_t texture,uint32_t width,uint32_t height) {
    return ImageQueue::copyColor(texture,width,height);
}

extern "C" void fo2_set_mip_target(uint32_t texture,uint32_t cube,uint32_t face) {
    if (!SessionQueue::current() || !ImageQueue::ready() || !ImageQueue::bindMip(texture,cube,face,0))
        throw std::runtime_error("Invalid mip attachment");
}

extern "C" void fo2_set_depth_attachment(uint32_t handle) {
    if (!SessionQueue::current() || !ImageQueue::ready() || !ImageQueue::bindDepth(handle))
        throw std::runtime_error("Invalid depth attachment");
}

extern "C" void fo2_save_attachments() {
    if (!SessionQueue::current() || !ImageQueue::ready() || !ImageQueue::save())
        throw std::runtime_error("Missing color attachment");
}
extern "C" int fo2_restore_attachments() {
    const auto restored=ImageQueue::restore();
    if (!restored) throw std::runtime_error("Missing attachment snapshot");
    return restored==2;
}

bool fo2CanUploadMip(UploadMip mip) {
    if (mip.face>=6 || mip.level>=32 || ImageQueue::aliased(mip.texture) ||
        ImageQueue::busy(mip.texture,mip.face*32+mip.level)) return false;
    auto image=ImageQueue::image(mip.texture);
    return image && mip.face<image->faces && mip.level<image->levels && !image->depth;
}

fo2guest::SurfaceInfo guestSurfaceInfo(uint32_t handle,UploadMip mip) {
    fo2guest::SurfaceInfo info{};
    ImageQueue::access(mip.texture ? mip.texture : handle,mip,false,[&](const auto& view){
        info=view.info;
        return true;
    });
    return info;
}

bool uploadStartupBlocks(uint32_t surface,UploadMip mip,uint32_t format,const std::vector<uint8_t>& bytes) {
    const auto handle=mip.texture ? mip.texture : surface;
    if (mip.face || mip.level || (!mip.texture && !ImageQueue::prepareWrite(surface))) return false;
    return ImageQueue::access(handle,mip,true,[&](const fo2guest::PixelView& entry) -> bool {
        if (!entry.startup) return false;
        const auto& view=entry.compressed;
        auto& texture=view.texture;
        if (!texture || texture->format!=format || view.face || view.level || texture->faces!=1 ||
            texture->width!=texture->height || (texture->width!=1024 && texture->width!=2048)) return 0;
        auto& raw=texture->bytes(0,0);
        if (bytes.size()!=raw.size()) return 0;
        // The texture stores RGBA for rendering and the original blocks for
        // guest locks. Only commit the block shadow after a successful upload.
        auto decoded=texturePixels(texture->mode(),texture->width,texture->height,bytes.data(),bytes.size());
        const uint32_t pitch=texture->width*4;
        if (!entry.target.upload({decoded.data(),decoded.size(),pitch,texture->height,pitch})) return 0;
        std::copy(bytes.begin(),bytes.end(),raw.begin());
        return 1;
    });
}

bool transferPackedSurface(uint32_t handle,UploadMip mip,fo2guest::SurfaceInfo dst,std::vector<uint8_t>& bytes,bool upload) {
    if (!dst.height || bytes.empty()) return false;
    if (mip.texture) handle=mip.texture;
    else if (upload && !ImageQueue::prepareWrite(handle)) return false;
    return ImageQueue::access(handle,mip,true,[&](const fo2guest::PixelView& entry) {
        const auto& info=entry.info;
        if (info.width!=dst.width || info.height!=dst.height || info.format!=dst.format) return false;
        const auto& target=entry.target;
        const uint32_t pitch=uint32_t(bytes.size()/dst.height);
        return upload ? target.upload({bytes.data(),bytes.size(),pitch,dst.height,pitch})
                      : target.read(bytes.data(),bytes.size(),pitch);
    });
}

uint32_t guestFrameBitmap(const fo2guest::BitmapRect* crop,std::vector<uint8_t>& out) {
    return ImageQueue::capture([&](const void* bgra,uint32_t width,uint32_t height,int32_t pitch){
        return fo2guest::surfaceBitmap(bgra,width,height,pitch,crop,out);
    });
}

extern "C" uint32_t fo2_create_depth(uint32_t output,uint32_t formatOut,uint32_t width,
                                     uint32_t height,uint32_t wide) {
    if (!output || !formatOut || output==formatOut) return invalidCall;
    write(output,0);
    write(formatOut,0);
    if (!ImageQueue::device() || !width || !height) return invalidCall;
    const auto tag=fo2guest::chooseDepthTag(wide!=0,ImageQueue::supportsDepth);
    if (!tag) return notAvailable;
    const auto handle=ImageQueue::depth(width,height,tag);
    if (!handle) return invalidCall;
    write(output,handle);
    write(formatOut,tag);
    return 0;
}

extern "C" uint32_t fo2_create_image(uint32_t output,uint32_t width,uint32_t height,uint32_t levels,
                                     uint32_t faces,uint32_t usage,uint32_t format,uint32_t pool) {
    if (!ImageQueue::device() || !output || !width || !height || (faces!=1 && (faces!=6 || width!=height)))
        return invalidCall;
    const auto handle=ImageQueue::create({width,height,levels,faces,usage,format,pool,pendingBlockChain});
    write(output,handle);
    return handle ? 0 : invalidCall;
}

extern "C" uint32_t fo2_image_levels(uint32_t handle) {
    const auto image=ImageQueue::image(handle);
    if (!image) return 0;
    ImageQueue::countQuery(false);
    return image->levels;
}

extern "C" uint64_t fo2_image_extent(uint32_t handle,uint32_t level) {
    const auto image=ImageQueue::image(handle);
    if (!image || level>=image->levels || level>=32) return 0;
    ImageQueue::countQuery(true);
    return (uint64_t(std::max(1u,image->height>>level))<<32)|std::max(1u,image->width>>level);
}

extern "C" uint32_t fo2_update_image(uint32_t source,uint32_t destination) {
    if (!ImageQueue::ready() || !ImageQueue::copy(source,destination)) return invalidCall;
    return 0;
}

extern "C" uint32_t fo2_map_image(uint32_t handle,uint32_t face,uint32_t level,uint32_t out,
                                  uint32_t rect,uint32_t flags) {
    const auto image=ImageQueue::image(handle);
    if (!image || !out || level>=32 || level>=image->levels || face>=image->faces)
        return invalidCall;
    if (ImageQueue::busy(handle,face*32+level)) return invalidCall;
    UploadMip mip{handle,face,level};
    if (ImageQueue::stageMip(mip,false,image->faces==1,out,rect,flags)) return 0;
    return ImageQueue::map(handle,mip,image->faces!=1,out,rect,flags);
}

extern "C" uint32_t fo2_unmap_image(uint32_t handle,uint32_t face,uint32_t level) {
    const auto image=ImageQueue::image(handle);
    if (!image || level>=32 || level>=image->levels || face>=image->faces) return invalidCall;
    if (ImageQueue::stageMip({handle,face,level},true,image->faces==1,0,0,0)) return 0;
    return ImageQueue::finish(handle,face*32+level);
}

extern "C" uint32_t fo2_map_surface(uint32_t handle,uint32_t out,uint32_t rect,uint32_t flags) {
    if (!out || !ImageQueue::surface(handle,true)) return invalidCall;
    if (ImageQueue::stageSurface(handle,false,out,rect,flags)) return 0;
    return ImageQueue::map(handle,{},false,out,rect,flags);
}

extern "C" uint32_t fo2_unmap_surface(uint32_t handle) {
    if (!ImageQueue::surface(handle,false)) return invalidCall;
    if (ImageQueue::stageSurface(handle,true,0,0,0)) return 0;
    return ImageQueue::finish(handle,0);
}

extern "C" uint32_t fo2_release_image(uint32_t handle) {
    return ImageQueue::release(handle);
}

extern "C" uint32_t fo2_select_upload(uint32_t handle,uint32_t face,uint32_t level,
                                     uint32_t output,uint32_t* local) {
    local[0]=0;
    const auto image=ImageQueue::image(handle);
    if (!image || !output || face>=image->faces || level>=image->levels || level>=32)
        return invalidCall;
    if (ImageQueue::busy(handle,face*32+level)) return invalidCall;
    if (!std::getenv("FO2_VERIFY_PACKED_SURFACES") && fo2CanUploadMip({handle,face,level})) {
        write(output,0);
        local[0]=handle;
        local[1]=face;
        local[2]=level;
        return 0;
    }
    // Reference conversion and aliased levels need an owned surface. Its
    // release follows the conversion, even when conversion returns failure.
    const auto view=ImageQueue::view(handle,face,level);
    write(output,view);
    return view ? 0 : invalidCall;
}
