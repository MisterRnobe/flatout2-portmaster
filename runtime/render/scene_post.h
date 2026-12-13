#pragma once
#include "commands.h"
#include <algorithm>

namespace fo2render {
// Verified color correction and bloom programs. Follow their actual texture
// dependencies, since the fullscreen copy program also runs outside races.
struct ScenePost {
    std::shared_ptr<Image> scene,copy,filtered,graded,bloom,previousBloom;
    void reset(){*this={};}
    // The guest clamps each postprocess texture axis to its D3D9 limit.
    bool postSize(const Image& image) const {
        return (image.width==scene->width && image.height==scene->height) ||
            (image.width==std::min(scene->width,2048u) && image.height==std::min(scene->height,2048u));
    }
    void copied(const std::shared_ptr<Image>& from,const std::shared_ptr<Image>& to) {
        if (scene && scene==from && !graded && to && postSize(*to))
            copy=to;
    }
    bool replace(const Draw& d) {
        if (!scene) return false;
        if (d.hudBoundary) {reset();return false;}
        if (!d.color || !d.textures[0] || !d.vs || !d.ps || d.raster.depthWrite ||
            d.raster.stencilOn || (d.count!=4 && d.count!=24)) return false;
        auto& dst=d.color;
        auto& src=d.textures[0];
        auto vs=d.vs->hash,ps=d.ps->hash;
        bool full=dst==scene || (copy && dst->width==copy->width && dst->height==copy->height);
        if (vs==0x5b24c377c9d19ed4ull && full && d.count==4) {
            if (ps==0xd3e818d4b538ef8dull && src==copy && dst!=scene && !d.raster.blendOn) {
                filtered=dst;return true;
            }
            if (ps==0x99af68edcaa75ccaull && src==filtered && dst==copy && !d.raster.blendOn) {
                graded=dst;return true;
            }
            if (ps==0x5f633082645a29c5ull && dst==scene)
                return d.raster.blendOn ? (src==bloom || src==previousBloom) : src==graded;
        }
        if (vs!=0xd408058fb2acc3b8ull) return false;
        if (dst->width==256 && dst->height==256 && dst!=scene && !d.raster.blendOn &&
            (((ps==0x565b4383aa122e79ull || ps==0x3244aba26dabdcc1ull) && src==graded && !bloom) ||
             ((ps==0x1607217ce5ddbf2eull || ps==0x1bfbe7f6ca067b94ull) && src==bloom))) {
            previousBloom=bloom;
            bloom=dst;return true;
        }
        return ps==0x8dbe047991133486ull && dst==scene && src==bloom && d.count==4 && d.raster.blendOn;
    }
};
}
