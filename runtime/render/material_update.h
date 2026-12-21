#pragma once
#include "material_state.h"
#include <algorithm>
#include <cstddef>
#include <vector>

namespace fo2render {
// Apply only the intersection of each semantic and a validated partial
// upload. No dependency on which shader is currently bound.
template<class Emit>
constexpr void materialSlices(bool vertex,unsigned first,const float* rows,unsigned count,Emit emit) {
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
        put(3,offsetof(M,post),sizeof(M::post));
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

// Build the inverse from the same semantic layout used by writes. Where a
// row feeds several properties, every destination receives identical bytes.
struct MaterialRowMap {
    struct Row { unsigned offset=0; bool mapped=false; unsigned limit=256; };
    std::array<Row,256> rows{};
    constexpr explicit MaterialRowMap(bool vertex) {
        float source[256*4]{};
        materialSlices(vertex,0,source,256,[&](unsigned offset,const float* src,unsigned bytes) {
            for (unsigned i=0;i<bytes;i+=16)
                rows[(src-source)/4+i/16]={offset+i,true};
        });
        unsigned next=0;
        for (auto& row:rows) if (!row.mapped) row.offset=next++;
        // Skip a whole mapped range (including large bone uploads) at once.
        for (unsigned i=255;i>0;--i)
            rows[i-1].limit=rows[i-1].mapped==rows[i].mapped ? rows[i].limit : i;
    }
};
inline constexpr MaterialRowMap vertexRows(true),pixelRows(false);

// Expose only gaps to the compatibility store, e.g. an unrecognized constant
// adjacent to a projection matrix. Never copy a bone palette a second time.
template<class Emit>
inline void unmappedRows(bool vertex,unsigned first,const float* rows,unsigned count,Emit emit) {
    if (!rows || first>256 || count>256-first) return;
    const auto& map=vertex ? vertexRows : pixelRows;
    for (unsigned i=first;i<first+count;) {
        const auto& row=map.rows[i];
        const unsigned end=std::min(first+count,row.limit);
        if (!row.mapped) emit(row.offset,rows+4*(i-first),end-i);
        i=end;
    }
}

struct UnmappedConstants {
    using Row=std::array<float,4>;
    std::vector<Row> vs,ps;
    void store(bool vertex,unsigned offset,const float* src,unsigned count) {
        auto& dst=vertex ? vs : ps;
        if (dst.size()<offset+count) dst.resize(offset+count);
        std::memcpy(dst.data()+offset,src,count*sizeof(Row));
    }
    bool read(const fo2render::MaterialState& material,bool vertex,unsigned first,
              void* output,unsigned count) const {
        if (!output || first>256 || count>256-first) return false;
        const auto& bank=vertex ? vs : ps;
        const auto& map=vertex ? vertexRows : pixelRows;
        auto* dst=static_cast<unsigned char*>(output);
        for (unsigned i=0;i<count;++i,dst+=16) {
            const auto row=map.rows[first+i];
            if (row.mapped)
                std::memcpy(dst,reinterpret_cast<const unsigned char*>(&material)+row.offset,16);
            else if (row.offset<bank.size()) std::memcpy(dst,bank[row.offset].data(),16);
            else std::memset(dst,0,16);
        }
        return true;
    }
};

inline void updateMaterial(fo2render::MaterialState& p,bool vertex,unsigned first,
                           const float* rows,unsigned count) {
    materialSlices(vertex,first,rows,count,[&](unsigned offset,const float* src,unsigned bytes) {
        std::memcpy(reinterpret_cast<unsigned char*>(&p)+offset,src,bytes);
    });
}
}
