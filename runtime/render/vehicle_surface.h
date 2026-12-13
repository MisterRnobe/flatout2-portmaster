#pragma once
#include "trace_car_material.h"
namespace fo2render {
// The same draw contract is used by raster and ray-hit materials. Unrecognized
// declarations must keep the original program, including skinned occupants.
inline bool vehicleGlassDraw(const Draw& d) {
    return d.ps && d.ps->rtSurface==MaterialCue::Glass && d.ps->cubeSamplerMask==6 &&
           !d.effects[0] && d.textures[1] && d.textures[1]->faces==6;
}
inline bool vehicleBodyDraw(const Draw& d) {
    if (!traceCarDrawEligible(d) || d.ps->rtSurface!=MaterialCue::CarPaint) return false;
    unsigned slots=0;
    for (auto a:d.attributes) {
        if (a.slot>=4) continue;
        if (slots&(1u<<a.slot)) return false;
        if (a.type!=(a.slot==2 ? Element::Color : a.slot==3 ? Element::Float2 : Element::Float3))
            return false;
        slots|=1u<<a.slot;
    }
    for (unsigned i=0;i<4;i++)
        if (!d.textures[i] || d.textures[i]->faces!=(i%2 ? 6u : 1u)) return false;
    return slots==15;
}
}
