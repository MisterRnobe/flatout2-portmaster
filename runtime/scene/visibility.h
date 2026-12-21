#pragma once
#include "live.h"
#include <algorithm>
#include <cmath>

namespace fo2scene {
// Inward-facing world-space planes relative to the camera. Use the same
// off-axis projection and z sign as nativeVS. Ignore the far plane and
// expand the side planes slightly to tolerate viewport jitter.
class Visibility {
    struct Plane { float n[3]{},d=0; };
    Plane planes[5]{};
    bool valid=false;
    Matrix camera{},projection{};

    float distance(const Plane& p,const Matrix& world) const {
        float d=p.d;
        for (unsigned j=0;j<3;++j) d+=p.n[j]*(world[12+j]-camera[12+j]);
        return d;
    }
public:
    bool matches(const Matrix& c,const Matrix& p) const { return c==camera && p==projection; }
    void reset(const Matrix& c,const Matrix& p) {
        valid=false;
        camera=c; projection=p;
        if (!(p[0]>0 && p[5]>0 && std::abs(p[11])==1 && p[15]==0)) return;
        for (float v:c) if (!std::isfinite(v)) return;
        for (float v:p) if (!std::isfinite(v)) return;
        for (unsigned k=0;k<5;++k) {
            Plane plane{};
            for (unsigned j=0;j<4;++j) {
                float a=k==4 ? p[4*j+2] :
                    1.01f*p[4*j+3]+(k%2 ? -1.f : 1.f)*p[4*j+k/2];
                if (j==3) plane.d=a;
                else {
                    if (j==2) a*=p[11];
                    for (unsigned i=0;i<3;++i) plane.n[i]+=a*c[4*j+i];
                }
            }
            auto& n=plane.n;
            float length=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
            if (!(length>1e-6f && std::isfinite(length))) return;
            for (auto& v:n) v/=length;
            plane.d/=length;
            planes[k]=plane;
        }
        valid=true;
    }

    // A shadow receiver must lie along a ray from the caster away from
    // the sun. For each plane bound the possible travel distance using
    // the most favorable box corner. Only reject an empty intersection.
    bool intersects(const Bounds& b,const Matrix& world,const float* toSun=nullptr) const {
        if (!valid) return true;
        for (unsigned j=0;j<3;++j)
            if (!(b.lo[j]<=b.hi[j]) || !std::isfinite(b.lo[j]) || !std::isfinite(b.hi[j])) return true;
        float start=0,end=shadowDepth+1;
        for (const auto& p:planes) {
            float best=distance(p,world);
            for (unsigned j=0;j<3;++j) {
                float a=0;
                for (unsigned i=0;i<3;++i) a+=p.n[i]*world[4*j+i];
                best+=a*(a>0 ? b.hi[j] : b.lo[j]);
            }
            if (!std::isfinite(best)) return true;
            if (!toSun) {
                if (best<-.01f) return false;
                continue;
            }
            // Four far-tile texels cover the diagonal 4x4 PCF footprint.
            best+=4*farShadowSpan/shadowSize+.01f;
            float slope=0;
            for (unsigned i=0;i<3;++i) slope+=p.n[i]*toSun[i];
            if (slope>0) end=std::min(end,best/slope);
            else if (slope<0) start=std::max(start,best/slope);
            else if (best<0) return false;
            if (start>end) return false;
        }
        return true;
    }

    bool caster(const Item& item,const Matrix& sun) const {
        const auto& w=item.mesh.world;
        if (!item.bounded || w[3] || w[7] || w[11] || w[15]!=1) return true;
        float direction[3]{},length=0;
        for (unsigned i=0;i<3;++i) {
            direction[i]=-shadowDepth*sun[4*i+2];
            length+=direction[i]*direction[i];
        }
        if (!(std::abs(length-1)<.0001f)) return true;
        return intersects(item.staticBox,w,direction);
    }

    bool visible(const Item& item) const {
        if (!valid || !item.mesh.vertices) return true;
        const auto& w=item.mesh.world;
        // A single visible point suffices to keep the item. Most submitted
        // geometry needs no additional scan of the current posed stream.
        float v[3],delta[3]{};
        std::memcpy(v,item.vertices().data()+size_t(item.first())*item.mesh.stride,sizeof v);
        for (unsigned i=0;i<3;++i) {
            delta[i]=w[12+i]-camera[12+i];
            for (unsigned j=0;j<3;++j) delta[i]+=v[j]*w[4*j+i];
        }
        for (auto& p:planes) {
            float d=p.d;
            for (unsigned i=0;i<3;++i) d+=p.n[i]*delta[i];
            if (d<-.01f) return intersects(bounds(item),w);
        }
        return true;
    }
};
}
