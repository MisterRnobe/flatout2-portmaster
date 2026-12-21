#pragma once
#include "view_traversal.h"

namespace fo2scene {
// A one-based binary heap. Split children overlap to include surfaces
// straddling a boundary. Leaves also supply a far depth for sorting.
struct PartitionView {
    using Point=std::array<float,3>;
    std::vector<float> depths;

    template<class Source>
    bool walk(ViewTraversal& tree,Source& src,Point lo,Point hi,
              uint32_t index=1,uint32_t mask=63) {
        uint32_t axis;
        float split;
        if (++tree.nodes>65536 || !src.node(index,axis,split)) return false;
        if (axis==3) {
            ViewTraversal::Surface s;
            bool enabled;
            if (!src.leaf(index,s,enabled)) return false;
            if (!enabled) return true;
            auto& box=s.box;
            int bits=tree.clip(box.center,box.extent,0,mask,true);
            if (bits<0) return true;
            const auto& a=tree.absolute[0];
            double radius=(double(a[2])*box.extent[2]+double(a[1])*box.extent[1])+double(a[0])*box.extent[0];
            float depth=float(tree.distance(0,box.center)+radius);
            if (!std::isfinite(depth) || !tree.append(s.object,bits)) return false;
            depths.push_back(depth);
            return true;
        }
        if (axis>2 || !std::isfinite(split) || index>UINT32_MAX/2) return false;
        Point center,extent;
        for (unsigned i=0;i<3;++i) {
            extent[i]=float((double(hi[i])-lo[i])*.5);
            center[i]=lo[i]+extent[i];
        }
        int bits=tree.clip(center.data(),extent.data(),0,mask,true);
        if (bits<0) return true;
        auto left=hi,right=lo;
        left[axis]=split+(axis==1 ? 2.5f : 3.f);
        right[axis]=axis==1 ? split : split-3.f;
        return walk(tree,src,lo,left,index*2,bits) && walk(tree,src,right,hi,index*2+1,bits);
    }
};
}
