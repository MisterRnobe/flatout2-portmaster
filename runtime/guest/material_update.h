#pragma once
#include "../render/material_state.h"
#include <algorithm>
#include <cstddef>

namespace fo2guest {
// Apply only the intersection of each semantic and a validated partial
// upload. No dependency on which shader is currently bound.
template<class Emit>
inline void materialSlices(bool vertex,unsigned first,const float* rows,unsigned count,Emit emit) {
    using M=fo2render::MaterialState;
    static_assert(std::is_standard_layout_v<M>);
    if (!rows || !count || first>=256 || count>256-first) return;
    auto put=[&](unsigned base,unsigned offset,unsigned bytes) {
        const unsigned lo=std::max(base,first);
        const unsigned hi=std::min(base+bytes/16,first+count);
        if (lo<hi) emit(offset+(lo-base)*16,rows+(lo-first)*4,(hi-lo)*16);
    };
    if (!vertex) {
        put(0,offsetof(M,visibility),sizeof(M::visibility));
        put(1,offsetof(M,light),sizeof(M::light));
        put(7,offsetof(M,filterWeight),sizeof(M::filterWeight));
        return;
    }
    put(0,offsetof(M,projectionMatrix),sizeof(M::projectionMatrix));
    put(4,offsetof(M,world),sizeof(M::world));
    put(8,offsetof(M,eye),sizeof(M::eye));
    put(14,offsetof(M,waterTime),sizeof(M::waterTime));
    put(15,offsetof(M,lightingScale),sizeof(M::lightingScale));
    put(17,offsetof(M,ambient),sizeof(M::ambient));
    put(20,offsetof(M,direction),sizeof(M::direction));
    put(21,offsetof(M,sunlight),sizeof(M::sunlight));
    put(22,offsetof(M,highlight),sizeof(M::highlight));
    put(32,offsetof(M,tint),sizeof(M::tint));
    put(32,offsetof(M,taps),sizeof(M::taps));
    put(33,offsetof(M,fresnel),sizeof(M::fresnel));
    put(33,offsetof(M,skinProjection),sizeof(M::skinProjection));
    put(37,offsetof(M,bones),sizeof(M::bones));
    put(64,offsetof(M,waves),sizeof(M::waves));
    put(66,offsetof(M,waterEncoding),sizeof(M::waterEncoding));
    put(80,offsetof(M,waterFrustum),sizeof(M::waterFrustum));
    put(95,offsetof(M,intensity),sizeof(M::intensity));
}

inline void updateMaterial(fo2render::MaterialState& p,bool vertex,unsigned first,
                           const float* rows,unsigned count) {
    materialSlices(vertex,first,rows,count,[&](unsigned offset,const float* src,unsigned bytes) {
        std::memcpy(reinterpret_cast<unsigned char*>(&p)+offset,src,bytes);
    });
}
}
