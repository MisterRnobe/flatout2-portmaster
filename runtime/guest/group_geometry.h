#pragma once
#include "../scene/material_batch.h"

#include <cmath>

// Producer-side identity. A recycled guest key or native pointer must
// never authorize a batch prepared before retirement.
namespace fo2guest {
struct GroupContext {
    uint64_t generation=0;
    uint64_t presentation=0;
    explicit operator bool() const { return generation!=0; }
};
}
fo2guest::GroupContext fo2GroupContext();
bool fo2GroupCurrent(fo2guest::GroupContext);
bool fo2GroupBindings(fo2guest::GroupContext context,uint32_t declaration,uint32_t mask,const uint32_t* textures,
                      const float*& clipW);
bool fo2GroupBuffer(uint32_t handle,bool index,uint32_t offset,uint32_t bytes);

namespace fo2guest {
// The producer checks the pending transform during preparation and the actual
// register at submission. Missing constants leave the decision to the consumer.
inline bool acceptsRange(const fo2scene::MaterialBatch& batch,unsigned stride,const float* w,
                         const fo2scene::MaterialRoutes& routes=fo2scene::materialRoutes()) {
    if (const auto expected=fo2scene::postStride(batch.program))
        return stride==expected && !batch.indexed && batch.strip;
    if (batch.program==fo2scene::GroupProgram::Water ? stride!=16 : !routes.accepts(stride)) return false;
    if (w && stride!=12 && !(stride==36 && routes.shadows) &&
        !(routes.overlays && (stride==24 || stride==28)) &&
        std::fabs(w[0])+std::fabs(w[1])+std::fabs(w[2])<1e-6f) return false;
    if (stride==24 && !batch.indexed && batch.strip) {
        auto sparks=std::getenv("FO2_SPARKS");
        if (sparks && *sparks=='0') return false;
    }
    return true;
}

// The renderer shares two upload rings with other producers. A stride
// change rounds the vertex cursor up before testing the remaining space.
struct GroupRing {
    uint32_t offset=0,first=0,remaining=0,available=0;
    bool reserve(uint32_t capacity,uint32_t previous,uint32_t stride,uint32_t bytes) {
        if (!stride || !bytes || bytes%stride || bytes>capacity || offset>capacity) return false;
        if (previous!=stride) {
            first=uint32_t((uint64_t(offset)+stride-1)/stride);
            if (first>capacity/stride) offset=0;
            else offset=first*stride;
        }
        if (bytes>capacity-offset) offset=0;
        first=offset/stride;
        remaining=capacity-offset;
        available=remaining/stride;
        return true;
    }
};

// Snapshot range metadata before changing any bindings. Streaming data
// is copied into the resource queue in draw order, including ring wraps.
struct GroupGeometry {
    uint32_t stream=0,stride=0,indices=0,tint=0;
    uint32_t vertexData=0,indexData=0,vertexBytes=0,indexBytes=0,format=0,object=0;
    uint32_t update=0,updateOffset=0;
    fo2scene::MaterialBatch range{};
    template<class Read> bool prepare(uint32_t address,Read read,bool standalone=false) {
        *this={};
        object=address;
        uint32_t h[13],vb[10];
        if (!object || object>UINT32_MAX-51 || !read(object,h,sizeof h) ||
            (!fo2scene::materialRoutes().accepts(h[4]) &&
             !(standalone && h[4]==16 && h[3]==0x42 && h[5]==5 && h[9] && h[10]))) return false;
        stride=h[4]; tint=h[1]; format=h[3];
        if (!h[9]) {
            vertexData=h[11];
            vertexBytes=(h[6]&65535)*stride;
            if (!vertexData || !vertexBytes || vertexData>UINT32_MAX-(vertexBytes-1)) return false;
        } else {
            if (h[9]>UINT32_MAX-39 ||
                !read(h[9],vb,sizeof vb) || !vb[9] || vb[7]!=stride) return false;
            stream=vb[9];
            if (h[11] && (h[2]&0x4000)) {
                if (h[9]>UINT32_MAX-63) return false;
                update=h[9];
                updateOffset=((h[7]>>16)+(h[8]&65535))*stride;
                vertexData=h[11];
                vertexBytes=(h[6]&65535)*stride;
                if (!vertexBytes || vertexData>UINT32_MAX-(vertexBytes-1)) return false;
            }
        }
        const bool indexed=(h[7]&65535)!=0;
        if (indexed) {
            if (!h[10]) {
                indexData=h[12];
                indexBytes=(h[7]&65535)*2;
                if (!indexData || indexData>UINT32_MAX-(indexBytes-1)) return false;
            } else if (h[10]>UINT32_MAX-31 || !read(h[10]+28,&indices,4) || !indices) return false;
        }
        return fo2scene::materialBatch(indexed,h[5],(indexed ? h[8] : h[7])>>16,
            h[6]>>16,h[7]>>16,h[8]&65535,h[6]&65535,range);
    }
};
}
