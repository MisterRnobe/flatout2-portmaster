#pragma once
#include "images.h"
#include "frame_submission.h"
#include "dxt_shadow.h"
#include "../render/image.h"
#include "../render/pixel_storage.h"
#include <functional>

namespace fo2guest {
struct PixelView {
    fo2render::PixelTarget target;
    SurfaceInfo info;
    CompressedView compressed;
    bool startup;
};
using PixelAccess=std::function<bool(const PixelView&)>;
// The mapped BGRA span is borrowed only for the duration of this call.
using FrameAccess=std::function<bool(const void*,uint32_t,uint32_t,int32_t)>;
using Levels=std::vector<fo2render::Bytes>;
struct ImageAllocation {
    uint32_t width,height,levels,faces,usage,format,pool;
    bool blocks;
};
// Access callbacks run synchronously. Uploads own their payloads on return.
struct ImageQueue {
    static bool ready();
    static bool device();
    static bool supportsDepth(uint32_t);
    static uint32_t depth(uint32_t,uint32_t,uint32_t);
    static uint32_t create(ImageAllocation);
    static std::shared_ptr<fo2render::Image> image(uint32_t);
    static void countQuery(bool extent);
    static bool copy(uint32_t,uint32_t);
    static bool busy(uint32_t,uint32_t);
    static bool aliased(uint32_t);
    static uint32_t view(uint32_t,uint32_t,uint32_t);
    static bool stageMip(UploadMip,bool end,bool single,uint32_t,uint32_t,uint32_t);
    static bool surface(uint32_t,bool begin);
    static bool stageSurface(uint32_t,bool,uint32_t,uint32_t,uint32_t);
    static uint32_t map(uint32_t,UploadMip,bool cube,uint32_t,uint32_t,uint32_t);
    static uint32_t finish(uint32_t,uint32_t);
    static uint32_t release(uint32_t);
    static bool prepareWrite(uint32_t);
    static bool access(uint32_t,UploadMip,bool ordered,const PixelAccess&);
    static uint32_t capture(const FrameAccess&);
    static Fo2CopyResult copyColor(uint32_t,uint32_t,uint32_t);
    static bool bindMip(uint32_t,bool,unsigned,unsigned);
    static bool bindDepth(uint32_t);
    static bool save();
    static int restore();
    static fo2render::TexturePath path();
    static std::shared_ptr<CompressedTexture> shadow(uint32_t);
    static void blocks(uint32_t,Levels,Levels);
    static void rgba(uint32_t,unsigned,const fo2render::Bytes&,fo2render::Bytes);
};
}
