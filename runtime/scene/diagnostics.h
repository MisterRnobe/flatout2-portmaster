#pragma once
#include <cstdlib>
#include <cstring>
namespace fo2scene {
enum class Skip { Off, Adapter, Encoder };
inline Skip skip() {
    static const Skip mode=[] {
        const char* value=std::getenv("FO2_SKIP_DRAWS");
        if (value && !std::strcmp(value,"adapter")) return Skip::Adapter;
        if (value && !std::strcmp(value,"encoder")) return Skip::Encoder;
        return Skip::Off;
    }();
    return mode;
}
}
