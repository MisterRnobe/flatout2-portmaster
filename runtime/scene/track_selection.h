#pragma once
#include "frame.h"
#if defined(FO2_GLES2) && defined(__ARM_NEON)
#include "box4.h"
#endif
#include <cmath>
#include <cstring>

namespace fo2scene {
// Camera frustum in the same column-major convention as nativeVS.
// Reject only boxes wholly outside one clip plane, including Metal z in [0,w].
inline bool visibleBoxScalar(const Bounds& b,const Matrix& camera,
                       const Matrix& p) {
    unsigned outside=63;
    for (unsigned corner=0;corner<8;++corner) {
        float v[4]={0,0,0,1},clip[4]{};
        for (unsigned j=0;j<3;++j) for (unsigned i=0;i<3;++i)
            v[j]+=camera[4*j+i]*(((corner>>i)&1 ? b.hi[i]:b.lo[i])-camera[12+i]);
        v[2]*=p[11];
        for (unsigned j=0;j<4;++j) for (unsigned i=0;i<4;++i) clip[j]+=p[4*i+j]*v[i];
        float w=clip[3];
        outside&=(clip[0]<-w) | ((clip[0]>w)<<1) | ((clip[1]<-w)<<2) |
                 ((clip[1]>w)<<3) | ((clip[2]<0)<<4) | ((clip[2]>w)<<5);
        if (!outside) return true;
    }
    return false;
}

inline bool visibleBox(const Bounds& b,const Matrix& camera,const Matrix& p) {
#if defined(FO2_GLES2) && defined(__ARM_NEON)
    return visibleBox4(b,camera,p);
#else
    return visibleBoxScalar(b,camera,p);
#endif
}

// A static surface has an authored box independent of its resident mesh.
// Use the original center and half extents to avoid rounding the depth twice.
struct TrackSurface {
    uint32_t mesh=0,material=0,slot=0,depthKey=0;
    Bounds box{};
    bool tree=false,visible=false;
    bool projectDepth(const float* center,const float* half,bool reverse,const Matrix& camera) {
        double depth=0,extent=0;
        for (int j=2;j>=0;--j) {
            if (!(half[j]>=0) || !std::isfinite(half[j]) || !std::isfinite(center[j])) return false;
            box.lo[j]=center[j]-half[j];
            box.hi[j]=center[j]+half[j];
            depth+=(double(center[j])-camera[12+j])*camera[8+j];
        }
        for (unsigned j=0;j<3;++j) extent+=std::abs(double(half[j])*camera[8+j]);
        float key=float(depth+(reverse ? extent : -extent)*0.9f);
        if (!std::isfinite(key)) return false;
        std::memcpy(&depthKey,&key,4);
        return true;
    }
    bool project(const float* center,const float* half,bool reverse,const Matrix& camera,const Matrix& p) {
        if (!projectDepth(center,half,reverse,camera)) return false;
        visible=visibleBox(box,camera,p);
        return true;
    }
};

// Indices refer to the current immutable track table. Do not retain the
// mask across a table rebuild. Visibility is independent of queue membership.
struct TrackSelection {
    Matrix camera{},projection{};
    std::vector<uint8_t> visible;
    std::vector<uint32_t> indices;
    size_t skipped=0;
    template<class Entries,class Index>
    void select(const Entries& entries,const Index& index,const Matrix& c,const Matrix& p) {
        camera=c;
        projection=p;
        indices.clear();
        skipped=0;
        auto test=[&](const Bounds& box){return visibleBox(box,c,p);};
        index.candidates(entries.size(),test,visible);
        if (visible.empty()) visible.assign(entries.size(),1);
        for (uint32_t i=0;i<entries.size();++i) {
            if (!visible[i]) { ++skipped; continue; }
            visible[i]=test(entries[i].box);
            if (visible[i]) indices.push_back(i);
        }
    }
};
}
