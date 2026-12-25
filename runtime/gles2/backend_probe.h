#pragma once
#include <cstddef>
#include <vector>

namespace fo2render::gles2 {
// Only active inside a diagnostic replay on the ordered render consumer.
struct BackendProbe {
    enum Mode { Full, Resident, Simple, Offscreen, Client, Stock, Fast };
    Mode mode;
    // Live A/B switches only at frame boundaries on the render thread.
    static inline thread_local bool clientArrays=true;
    struct Stream {
        unsigned name=0;
        size_t used=0,capacity=0;
        std::vector<size_t> sizes;
        size_t cursor=0;
    } stream[2];
    bool warm=false;
    unsigned uploads=0,shows=0;
    size_t bytes=0;
    static inline thread_local BackendProbe* active=nullptr;
    explicit BackendProbe(Mode m):mode(m) { active=this; }
    ~BackendProbe() { active=nullptr; }
    void begin(bool setup) {
        warm=setup;
        uploads=shows=0;
        bytes=0;
        for (auto& s:stream) s.used=s.cursor=0;
    }
    static inline thread_local bool fastShaders=true;
#ifdef FO2_BAKED_REPLAY
#ifdef FO2_SHADER_STAGES
    enum Stage { StockGLES, Grey, Single, Alpha, Light, Detail, NoTest, NoBlend, NoPlants, NoHUD, NoParticles, HUDDiscard, PlantDiscard, OtherDiscard, MaskHUD, MaskWorld, MaskBoth };
    static inline thread_local Stage stage=StockGLES;
    static inline thread_local unsigned directLight=0,fogged=0,detailDraws=0;
#ifdef FO2_EFFECT_SPLIT
    static inline thread_local unsigned particles=0;
#endif
    static bool lit() { return stage==Light || stage==Detail; }
#endif
    static inline thread_local bool flatReplay=false;
#endif
    static bool specialized() {
#ifdef FO2_BAKED_REPLAY
        if (active && active->mode==Resident) return !flatReplay;
#endif
        return active ? active->mode==Fast : fastShaders;
    }
    static bool simple() {
#ifdef FO2_BAKED_REPLAY
        if (flatReplay) return true;
#endif
        return active && active->mode==Simple; }
};
}
