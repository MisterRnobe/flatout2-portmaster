#pragma once
#include <cstdlib>
#include <cstring>

namespace fo2scene {
// Enabled by Lite and direct iOS 12 race presets. In this mode the
// scene writes to the final color attachment without an HDR resolve.
inline bool directLDR() {
#ifdef FO2_COMPACT_GUEST_MEMORY
    static const bool enabled=[] {
        auto flag=std::getenv("FO2_SCENE_DIRECT_LDR");
        auto hdr=std::getenv("FO2_SCENE_HDR");
        return flag && !std::strcmp(flag,"1") && hdr && !std::strcmp(hdr,"0");
    }();
    return enabled;
#else
    return false;
#endif
}
inline bool postEnabled(const char* direct,const char* hdr,const char* unified,const char* shadows) {
    return (!direct || std::strcmp(direct,"0")) && hdr && !std::strcmp(hdr,"1") &&
        (!unified || std::strcmp(unified,"0")) &&
        (!shadows || (std::strcmp(shadows,"cascades") && std::strcmp(shadows,"mask") &&
                      std::strcmp(shadows,"foliage")));
}

// One entry per command arena. The producer owns scheduled and bypassed.
// Only the render thread writes seeded until the existing Present fence.
struct PostGate {
    // Frozen before publishing the first mesh. Host visibility can change
    // while the render thread is still consuming this arena.
    bool raceVisible=false;
    bool scheduled=false,bypassed=false,seeded=false;
    bool claim(bool available) {
        if (!raceVisible || !available || !scheduled || bypassed) return false;
        bypassed=true;
        return true;
    }
    bool missed() const { return bypassed && !seeded; }
    // Read only after Present. Empty menu frames prove nothing about HDR.
    // A successful scene seed proves the native pass can take over again.
    bool needsGuestPost(bool previous) const {
        return seeded ? false : missed() || previous;
    }
};
inline thread_local bool seededPost=false;
}
