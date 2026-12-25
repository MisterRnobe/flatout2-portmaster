#pragma once

namespace fo2render::gles2 {
// Only the replay consumer opts in. Clears and the final presentation quad
// are deliberately outside the scene draw count and the scissor override.
struct RasterProbe {
    bool pixel,skip;
    unsigned draws=0;
    static inline thread_local RasterProbe* active=nullptr;
    static bool issue() {
        if (!active) return true;
        ++active->draws;
        return !active->skip;
    }
    explicit RasterProbe(bool pixel,bool enabled,bool skip=false):pixel(pixel),skip(skip) {
        if (enabled) active=this;
    }
    ~RasterProbe() { if (active==this) active=nullptr; }
};
}
