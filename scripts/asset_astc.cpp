// Build tool only. Use the same DXT interpolation as a guest CPU readback.
#include "../runtime/guest/dxt_decode.h"
#include <astcenc.h>
#include <memory>

namespace {
struct Encoder {
    astcenc_context* context=nullptr;
    Encoder() {
        astcenc_config config{};
        if (astcenc_config_init(ASTCENC_PRF_LDR,4,4,1,ASTCENC_PRE_FASTEST,0,&config)==ASTCENC_SUCCESS)
            astcenc_context_alloc(&config,1,&context);
    }
    ~Encoder() { if (context) astcenc_context_free(context); }
};
}

extern "C" int encode_astc(unsigned mode,unsigned width,unsigned height,const uint8_t* src,
                           size_t size,uint8_t* dst,size_t capacity) noexcept {
    try {
        thread_local Encoder encoder;
        auto* ctx=encoder.context;
        if (!ctx || !width || !height || width>4096 || height>4096 ||
            capacity!=size_t((width+3)/4)*((height+3)/4)*16 ||
            size!=(mode==1 ? capacity/2 : capacity)) return 1;
        auto rgba=decodeDXT(mode,width,height,src,size);
        void* plane=rgba.data();
        astcenc_image image{width,height,1,ASTCENC_TYPE_U8,&plane};
        astcenc_swizzle channels{ASTCENC_SWZ_R,ASTCENC_SWZ_G,ASTCENC_SWZ_B,ASTCENC_SWZ_A};
        if (astcenc_compress_reset(ctx)!=ASTCENC_SUCCESS) return 2;
        return astcenc_compress_image(ctx,&image,&channels,dst,capacity,0);
    } catch (...) { return -1; }
}
