#pragma once
#include <functional>
#include <vector>

namespace fo2render::gles2 {
class Drawable;
// Diagnostic only. Buffer offsets and the static sky vertices survive the
// clip. Transient matrices must be copied. Never record client streams.
struct BakedFrame {
    std::vector<std::function<void()>> calls;
    unsigned draws=0,seen=0;
    bool half=false,thin=false;
#ifdef FO2_EFFECT_SPLIT
    bool drop=false;
#ifdef FO2_DISCARD_SPLIT
    unsigned hudTests=0,plantTests=0,otherTests=0;
#ifdef FO2_MASK_SPLIT
    unsigned maskHUD=0,maskWorld=0,masked=0;
#endif
#endif
    unsigned tested=0,blended=0,plants=0,hud=0,particles=0;
    void classify(bool test,bool blend,bool plant,bool screen,bool particle,bool skip) {
#ifdef FO2_DISCARD_SPLIT
        if (test) ++(screen ? hudTests : plant ? plantTests : otherTests);
#endif
        tested+=test;
        blended+=blend;
        plants+=plant;
        hud+=screen;
        particles+=particle;
        drop=skip;
    }
#endif
    bool valid=true;
    static inline thread_local BakedFrame* recording=nullptr;
};
void clearThin(Drawable&);
bool halfTarget(Drawable&,bool);
bool submitBaked(Drawable&, const BakedFrame&);
}
