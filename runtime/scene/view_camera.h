#pragma once
#include "frame.h"
#include <cmath>

namespace fo2scene {
// Camera basis and position are supplied by gameplay. Visibility uses
// row vectors and a zero-to-one clip depth, including off-axis views.
struct ViewCamera {
    struct Lens { float left,right,bottom,top,nearZ,farZ; uint32_t orthographic; };
    using Planes=std::array<std::array<float,4>,6>;
    Matrix view{},projection{},clip{};
    Planes planes{},absolute{};
    float scale=0;

    bool prepare(const Matrix& pose,const Lens& lens,int32_t pixels,float fov) {
        if (pixels<=0 || !std::isfinite(fov) || !(fov>0 && fov<3.141592653589793) ||
            !frustum(pose,lens)) return false;
        scale=float((pixels*.5)/std::tan(fov*.5));
        return std::isfinite(scale);
    }
    bool frustum(const Matrix& pose,const Lens& lens) {
        const double l=lens.left,r=lens.right,b=lens.bottom,t=lens.top,n=lens.nearZ,f=lens.farZ;
        if (!(r>l && t>b && f>n) || (!lens.orthographic && n<=0)) return false;
        view=identity;
        for (unsigned i=0;i<3;++i) {
            for (unsigned j=0;j<3;++j) view[4*j+i]=pose[4*i+j];
            const double x=double(pose[12])*pose[4*i],y=double(pose[13])*pose[4*i+1],
                         z=double(pose[14])*pose[4*i+2];
            // Preserve the sum order before rounding each translation.
            view[12+i]=float(-(i==0 ? (y+x)+z : (z+y)+x));
        }
        projection={};
        const double span=lens.orthographic ? 2 : 2*n;
        projection[0]=float(span/(r-l));
        projection[5]=float(span/(t-b));
        unsigned offset=lens.orthographic ? 12 : 8;
        projection[offset]=float((l+r)/(l-r));
        projection[offset+1]=float((b+t)/(b-t));
        projection[10]=float((lens.orthographic ? 1 : f)/(f-n));
        projection[14]=float((lens.orthographic ? n : f*n)/(n-f));
        projection[lens.orthographic ? 15 : 11]=1;
        for (unsigned i=0;i<16;i+=4) {
            for (unsigned j=0;j<4;++j) {
                double sum=0;
                for (unsigned k=0;k<4;++k) sum+=double(view[i+k])*projection[k*4+j];
                clip[i+j]=float(sum);
                if (!std::isfinite(clip[i+j])) return false;
            }
            float x=clip[i],y=clip[i+1],z=clip[i+2],w=clip[i+3];
            unsigned row=i/4;
            planes[0][row]=z;
            planes[1][row]=w-z;
            planes[2][row]=w+x;
            planes[3][row]=w-x;
            planes[4][row]=w-y;
            planes[5][row]=w+y;
        }
        for (unsigned i=0;i<planes.size();++i) {
            auto& p=planes[i];
            const double x=p[0],y=p[1],z=p[2];
            double length=std::sqrt((x*x+z*z)+y*y);
            if (!(length>0 && std::isfinite(length))) return false;
            for (unsigned j=0;j<4;++j) {
                p[j]=float(p[j]*(1./length));
                if (!std::isfinite(p[j])) return false;
                absolute[i][j]=std::abs(p[j]);
            }
        }
        return true;
    }
};
}
