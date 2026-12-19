#pragma once
#include "../scene/frame.h"
#include "../render/driver_pose.h"
#include <cmath>

namespace fo2guest {
// 5AB090 supplies the skinning scale, transposed view-projection and a
// palette of full matrices starting at vertex register 32.
struct DriverPalette {
    static constexpr unsigned maxBones=(256-37)/4;
    std::array<float,20+16*maxBones> rows{};
    uint32_t count=0;

    fo2render::DriverPose snapshot() const {
        if (count<9 || count>5+4*maxBones || (count-5)%4)
            throw std::logic_error("Invalid prepared driver palette");
        fo2render::DriverPose pose;
        std::copy_n(rows.begin(),4,pose.scale.begin());
        std::copy_n(rows.begin()+4,16,pose.clip.begin());
        pose.bones.assign(rows.begin()+20,rows.begin()+4*count);
        return pose;
    }

    template<class Read>
    bool prepare(uint32_t descriptor,Read read) {
        count=0;
        uint32_t pose[2];
        fo2scene::Matrix view,projection;
        if (!descriptor || descriptor>UINT32_MAX-7 || !read(descriptor,pose,8) ||
            !pose[0] || pose[0]>maxBones || !pose[1] ||
            pose[1]>UINT32_MAX-(64*pose[0]-1) ||
            !read(0x8e5f00,view.data(),64) || !read(0x8e5f40,projection.data(),64)) return false;
        rows[0]=rows[2]=1021.8f;
        rows[1]=rows[3]=1;
        for (unsigned i=0;i<4;++i) for (unsigned j=0;j<4;++j) {
            double sum=0;
            for (unsigned k=0;k<4;++k) sum+=double(view[i*4+k])*projection[k*4+j];
            rows[4+j*4+i]=float(sum);
        }
        for (unsigned b=0;b<pose[0];++b) {
            fo2scene::Matrix bone;
            if (!read(pose[1]+64*b,bone.data(),64)) return false;
            for (unsigned i=0;i<4;++i) for (unsigned j=0;j<4;++j)
                rows[20+b*16+j*4+i]=bone[i*4+j];
        }
        const auto size=5+4*pose[0];
        for (unsigned i=0;i<size*4;++i) if (!std::isfinite(rows[i])) return false;
        count=size;
        return true;
    }
};
}
