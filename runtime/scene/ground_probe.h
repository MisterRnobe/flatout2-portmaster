#pragma once
#include <array>
#include <cmath>
#include <cstdint>

namespace fo2scene {
// A downward segment through the static collision index. Distances are
// measured from the raised probe origin, not from the object's pivot.
struct GroundProbe {
    using Point=std::array<float,3>;
    struct Vertex { Point position; uint16_t u,v; };
    Point origin{};
    float distance=16,u=0,v=0;
    bool hit=false;
    enum Rounding { Nearest, Down, Up, Zero } rounding=Nearest;

    double round(double x) const {
        switch (rounding) {
        case Down: return std::floor(x);
        case Up: return std::ceil(x);
        case Zero: return std::trunc(x);
        default: return std::nearbyint(x);
        }
    }

    // One-sided Moller-Trumbore specialized to direction (0,-1,0).
    // Keep the original float stores and first triangle on equal depth.
    bool intersect(const Vertex& a,const Vertex& b,const Vertex& c) {
        Point e,f,t;
        for (unsigned i=0;i<3;++i) {
            e[i]=b.position[i]-a.position[i];
            f[i]=c.position[i]-a.position[i];
            t[i]=origin[i]-a.position[i];
        }
        float det=f[0]*e[2]-f[2]*e[0];
        if (det<1.e-6f) return false;
        float x=f[0]*t[2]-f[2]*t[0];
        if (x<0 || x>det) return false;
        float y=t[0]*e[2]-t[2]*e[0];
        if (y<0 || x+y>det) return false;
        float qx=t[1]*e[2]-t[2]*e[1],qz=t[0]*e[1]-t[1]*e[0];
        float inv=1.f/det;
        float depth=((qz*f[2]-y*f[1])+qx*f[0])*inv;
        if (!(depth>0 && depth<distance)) return false;
        distance=depth;
        hit=true;
        const float unit=1.f/65535;
        float wb=x*inv,wc=y*inv,wa=(1.f-wb)-wc;
        wa*=unit;
        wb*=unit;
        wc*=unit;
        u=(wc*c.u+wb*b.u)+wa*a.u;
        v=(wc*c.v+wb*b.v)+wa*a.v;
        return true;
    }

    // Wrap at texel centers in 16.16 fixed point. Each nibble is a
    // separate channel. The second channel is stored as float before fade.
    template<class Fetch>
    bool sample(uint32_t width,uint32_t height,Fetch fetch,uint16_t& result) const {
        if (!hit) { result=0xffff; return true; }
        if (!width || !height || width>65536 || height>65536 ||
            (width&(width-1)) || (height&(height-1)) ||
            !std::isfinite(u) || !std::isfinite(v) || std::abs(u)>2 || std::abs(v)>2) return false;
        auto coord=[&](double value,uint32_t size) {
            return uint32_t(int64_t(round((value*size-.5)*65536.)));
        };
        auto s=coord(u,width),t=coord(v,height);
        double x=(s&65535)/65536.,y=(t&65535)/65536.;
        uint8_t bytes[4];
        for (unsigned i=0;i<4;++i)
            if (!fetch(((s>>16)+(i&1))&(width-1),((t>>16)+(i>>1))&(height-1),bytes[i])) return false;
        auto channel=[&](unsigned shift) {
            auto value=[&](unsigned i){return double(((bytes[i]>>shift)&15)*17);};
            return ((value(0)*(1-x)*(1-y)+value(1)*(1-y)*x)+value(2)*(1-x)*y)+value(3)*y*x;
        };
        double low=channel(0);
        float high=float(channel(4));
        if (distance>8) {
            double fade=(double(distance)-8)*.125;
            float weight=float(1-fade);
            low=weight*low+fade*255;
            high=float(double(weight)*high+fade*255);
        }
        result=uint16_t(uint32_t(round(low))|(uint32_t(round(high))<<8));
        return true;
    }
};
}
