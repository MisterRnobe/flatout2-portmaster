#pragma once
#include <cstdlib>
#include <cstring>

namespace fo2scene {
inline bool postEnabled(const char* direct,const char* hdr,const char* unified,const char* shadows) {
    return (!direct || std::strcmp(direct,"0")) && hdr && !std::strcmp(hdr,"1") &&
        (!unified || std::strcmp(unified,"0")) &&
        (!shadows || (std::strcmp(shadows,"cascades") && std::strcmp(shadows,"mask") &&
                      std::strcmp(shadows,"foliage")));
}

// One entry per command arena. The producer owns scheduled and bypassed.
// Only the render thread writes seeded until the existing Present fence.
struct PostGate {
    bool scheduled=false,bypassed=false,seeded=false;
    bool claim(bool active) {
        if (!active || !scheduled || bypassed) return false;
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
