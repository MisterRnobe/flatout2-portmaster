#pragma once
#include <cmath>
#include <cstdint>

namespace fo2scene {
// Blend in stops. Close the aperture faster than it opens. After a gap
// (menu, suspended app, resize), ignore the previous luminance entirely.
struct ExposureStep {
    float close, open;
};
inline ExposureStep exposureStep(uint64_t frame,uint64_t last,double seconds,bool history) {
    if (!history || frame!=last+1 || !(seconds>=0 && seconds<.5)) return {1,1};
    return {float(-std::expm1(-seconds*3.0)),float(-std::expm1(-seconds*1.25))};
}
}
