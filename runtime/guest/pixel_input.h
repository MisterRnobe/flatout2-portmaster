#pragma once
#include "display_output.h"
#include "input_records.h"
#include "pixel_format.h"
#include "../render/pixel_input.h"

namespace fo2guest {
inline fo2render::TextureDescriptor textureDescriptor(uint32_t format,uint32_t usage,uint32_t pool) {
    return {pixelEncoding(format),bool(usage&fo2guest::keys::usage::RENDERTARGET),
            bool(usage&fo2guest::keys::usage::DEPTHSTENCIL),format,usage,pool};
}
}

inline std::shared_ptr<BackendTexture> backendAllocateTexture(fo2render::CommandContext* device,
    uint32_t w,uint32_t h,uint32_t levels,uint32_t faces,uint32_t usage,uint32_t format,
    uint32_t pool,TextureInit init=TextureInit::Full) {
    return backendAllocateTexture(device,w,h,levels,faces,fo2guest::textureDescriptor(format,usage,pool),init);
}
inline bool backendSupportsDepth(uint32_t tag) {
    return fo2guest::display::depth(fo2render::displayProfile(),tag);
}
inline std::shared_ptr<BackendSurface> backendDepthSurface(fo2render::CommandContext* device,
    uint32_t w,uint32_t h,uint32_t tag) {
    if (!device || !w || !h || !backendSupportsDepth(tag)) return {};
    return backendAllocateSurface(device,w,h,fo2render::attachmentDescriptor(tag,true));
}
inline std::shared_ptr<BackendSurface> backendPlainSurface(fo2render::CommandContext* device,
    uint32_t w,uint32_t h,uint32_t format,uint32_t pool) {
    return backendAllocateSurface(device,w,h,fo2guest::textureDescriptor(format,0,pool));
}
inline int32_t backendDescribe(const fo2render::PixelTarget& target,fo2guest::input::SurfaceRecord* out) {
    fo2render::PixelInfo info{};
    if (!out || !backendPixelInfo(target,info)) return fo2guest::keys::status::INVALIDCALL;
    *out={};
    out->Format=info.descriptor.formatTag;
    out->Type=fo2guest::keys::resource::SURFACE;
    out->Usage=info.descriptor.usageTag;
    out->Pool=info.descriptor.poolTag;
    out->MultiSampleType=fo2guest::keys::samples::NONE;
    out->Width=info.width;
    out->Height=info.height;
    return 0;
}
