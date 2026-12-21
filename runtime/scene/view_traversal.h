#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fo2scene {
// Input references are opaque to the traversal. Their resolution and the
// spatial index update belong to the scene adapter.
struct ViewTraversal {
    using Plane=std::array<float,4>;
    std::array<Plane,6> planes{},absolute{};
    struct Box { float center[3],extent[3]; };
    struct Pair { uint32_t object,mask; };
    struct Branch { Box box; uint32_t first,count; };
    struct Surface { Box box; uint32_t bit,object; };
    struct Cell { uint32_t link,padding; Box box; };
    struct Sphere { uint32_t next,padding,object,flags; float center[3],radius,size; };
    struct Work { uint32_t ref,mask; };
    std::vector<Work> stack,leaves;
    std::vector<Pair> visible;
    size_t capacity=0;
    uint32_t nodes=0,objects=0,masked=0;

    // Match the index builder's storage precision. Only the initial upper
    // Z bound remains in a double register until replaced or subtracted.
    template<class Read>
    static bool refit(Read read,uint32_t first,Box& box,unsigned& visited) {
        float low[3]{};
        double high[3]{};
        if (!first) return false;
        bool initial=true;
        for (uint32_t ref=first;ref;) {
            Sphere s;
            if (++visited>65536 || !read(ref,&s,sizeof s) ||
                !std::isfinite(s.radius) || s.radius<0) return false;
            for (unsigned k=0;k<3;++k) {
                if (!std::isfinite(s.center[k])) return false;
                double minValue=double(s.center[k])-s.radius;
                double maxValue=double(s.center[k])+s.radius;
                if (initial || minValue<low[k]) low[k]=float(minValue);
                if (initial || maxValue>high[k])
                    high[k]=(initial && k==2) ? maxValue : double(float(maxValue));
            }
            initial=false;
            ref=s.next;
        }
        for (unsigned k=0;k<3;++k) {
            box.extent[k]=float(high[k]-low[k])*.5f;
            box.center[k]=low[k]+box.extent[k];
            if (!std::isfinite(box.center[k]) || !std::isfinite(box.extent[k])) return false;
        }
        return true;
    }

    double distance(unsigned i,const float* c) const {
        auto& p=planes[i];
        return ((double(p[2])*c[2]+double(p[1])*c[1])+double(p[0])*c[0])+p[3];
    }
    // A bit survives only for a plane still intersecting the parent.
    // Preserve the sum order of the single-precision inputs in each loop.
    int clip(const float* center,const float* extent,float radius,uint32_t mask,bool alternate=false) const {
        int partial=0;
        for (unsigned i=0;mask;++i,mask>>=1) {
            if (!(mask&1)) continue;
            const double d=distance(i,center);
            double r=radius;
            if (extent) {
                const auto& a=absolute[i];
                const double x=double(a[0])*extent[0],y=double(a[1])*extent[1],z=double(a[2])*extent[2];
                r=alternate ? (z+x)+y : (z+y)+x;
            }
            if (d < -r) return -1;
            if (d <= r) partial|=1<<i;
        }
        return partial;
    }
    bool append(uint32_t object,uint32_t mask) {
        if (!object || visible.size()>=capacity) return false;
        visible.push_back({object,mask});
        return true;
    }

    template<class Source>
    bool fixed(Source& src,uint32_t root) {
        visible.clear();
        stack.clear();
        nodes=objects=masked=0;
        if (root) stack.push_back({root,63});
        while (!stack.empty()) {
            auto w=stack.back();
            stack.pop_back();
            Branch b;
            if (++nodes>65536 || !src.branch(w.ref,b)) return false;
            int mask=clip(b.box.center,b.box.extent,0,w.mask);
            if (mask<0) continue;
            if (!b.count) {
                if (!b.first || b.first>UINT32_MAX-32 || stack.size()>1022) return false;
                stack.push_back({b.first+32,uint32_t(mask)});
                stack.push_back({b.first,uint32_t(mask)});
                continue;
            }
            if (!b.first || b.count>65536-objects || b.count-1>(UINT32_MAX-b.first)/32) return false;
            objects+=b.count;
            for (unsigned j=0;j<b.count;++j) {
                Surface item;
                bool enabled;
                if (!src.surface(b.first+j*32,item,enabled)) return false;
                if (!enabled) { ++masked; continue; }
                int bits=clip(item.box.center,item.box.extent,0,mask,true);
                if (bits>=0 && !append(item.object,uint32_t(bits))) return false;
            }
        }
        return true;
    }

    template<class Source>
    bool moving(Source& src,uint32_t root,float scale) {
        if (!root || !std::isfinite(scale)) return false;
        stack.clear();
        leaves.clear();
        stack.push_back({root,63});
        unsigned visited=0,items=0;
        while (!stack.empty()) {
            auto w=stack.back();
            stack.pop_back();
            Cell cell;
            if (++visited>65536 || !src.cell(w.ref,cell)) return false;
            const bool leaf=cell.link&2;
            uint32_t first=cell.link&~3u;
            if (!first && leaf) continue;
            int bits=clip(cell.box.center,cell.box.extent,0,w.mask,!leaf);
            if (bits<0) continue;
            if (!first) return false;
            if (leaf) {
                if (leaves.size()>=512) return false;
                leaves.push_back({first,uint32_t(bits)});
            } else {
                if (first>UINT32_MAX-96 || stack.size()>1020) return false;
                for (unsigned j=4;j>0;--j) stack.push_back({first+(j-1)*32,uint32_t(bits)});
            }
        }
        for (auto w:leaves) {
            for (auto ref=w.ref;ref;) {
                Sphere s;
                if (++items>65536 || !src.sphere(ref,s)) return false;
                int bits=clip(s.center,nullptr,s.radius,w.mask);
                if (bits>=0 && double(scale)*s.size>distance(0,s.center) &&
                    !append(s.object,uint32_t(bits))) return false;
                ref=s.next;
            }
        }
        nodes+=visited;
        objects+=items;
        return true;
    }
};
}
