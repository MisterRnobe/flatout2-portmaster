#pragma once
#include "prepared_geometry.h"
#include "../render/geometry_schedule.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace fo2scene {
// Keep a separate projected box for every mesh. A coarse packet box
// would cover the empty space between distant pieces of track.
struct ProjectedBounds {
    std::vector<Bounds> boxes;
    bool intersects(const ProjectedBounds& other) const {
        for (auto& a:boxes) for (auto& b:other.boxes) {
            bool apart=false;
            for (int j=0;j<3;++j)
                apart|=a.hi[j]<b.lo[j] || b.hi[j]<a.lo[j];
            if (!apart) return true;
        }
        return false;
    }
    bool add(const Bounds& box,const Matrix& camera,const Matrix& projection) {
        for (int i=0;i<3;++i)
            if (!(box.lo[i]<=box.hi[i])) return false;
        Bounds region{{1,1,1},{-1,-1,0}};
        for (unsigned corner=0;corner<8;++corner) {
            float view[4]={0,0,0,1},clip[4]{};
            for (unsigned j=0;j<3;++j) for (unsigned i=0;i<3;++i)
                view[j]+=camera[4*j+i]*(((corner>>i)&1 ? box.hi[i]:box.lo[i])-camera[12+i]);
            view[2]*=projection[11];
            for (unsigned j=0;j<4;++j) for (unsigned i=0;i<4;++i)
                clip[j]+=projection[4*i+j]*view[i];
            // Projected extrema occur at corners only for positive w.
            if (!(clip[3]>.01f) || !std::isfinite(clip[3])) return false;
            for (unsigned j=0;j<3;++j) {
                const float v=clip[j]/clip[3];
                if (!std::isfinite(v)) return false;
                region.lo[j]=std::min(region.lo[j],v);
                region.hi[j]=std::max(region.hi[j],v);
            }
        }
        // Leave margin for raster rounding and depth quantization. A
        // possible equal depth at a common pixel preserves original order.
        for (unsigned j=0;j<3;++j) {
            float guard=j==2 ? .0001f : .005f;
            region.lo[j]-=guard;
            region.hi[j]+=guard;
        }
        boxes.push_back(region);
        return true;
    }
};

struct OpaqueStats {
    unsigned eligible=0,moves=0,before=0,after=0,pipelines=0,textures=0,constants=0;
};

class OpaqueOrder {
    static constexpr unsigned capacity=fo2render::GeometrySchedule::capacity;
    struct State {
        const Submission* packet=nullptr;
        ProjectedBounds bounds;
        bool projected=false,valid=false;
        bool project() {
            if (!projected) {
                projected=true;
                valid=true;
                for (auto& item:packet->items)
                    if (!bounds.add(item.staticBox,packet->camera,packet->projection)) {
                        valid=false;
                        break;
                    }
            }
            return valid;
        }
    };
    struct Changes {
        unsigned pipeline,texture,constant;
        Changes operator+(Changes b) const {
            return {pipeline+b.pipeline,texture+b.texture,constant+b.constant};
        }
        unsigned total() const { return pipeline+texture+constant; }
    };
    std::array<State,capacity> states{};
    std::array<unsigned,capacity> order{};
    static bool eligible(const Submission& p) {
        const auto& m=p.material;
        if (!p.images.base || !p.lighting.valid || p.items.empty() || m.part!=VehiclePart::None ||
            m.puddle || m.unlit || m.tree || m.cutout || m.surface.layered) return false;
        for (auto& item:p.items)
            if (!item.bounded || item.mesh.world!=identity || item.motionKey || item.rim ||
                !PreparedGeometry::validUV(item.mesh)) return false;
        return true;
    }
    static bool sameView(const Submission& a,const Submission& b) {
        return a.camera==b.camera && a.projection==b.projection && a.shadow==b.shadow &&
            a.lighting.toSun==b.lighting.toSun && a.lighting.sun==b.lighting.sun &&
            a.lighting.ambient==b.lighting.ambient;
    }
    Changes cost(unsigned i,unsigned j) const {
        auto& a=*states[order[i]].packet;
        auto& b=*states[order[j]].packet;
        auto& x=a.material.surface;
        auto& y=b.material.surface;
        return {x.layered!=y.layered || bool(a.images.detail)!=bool(b.images.detail),a.images.base!=b.images.base,
                x.environment!=y.environment || x.roughness!=y.roughness || x.metallic!=y.metallic};
    }
    bool separate(unsigned i,unsigned j) {
        auto& a=states[order[i]];
        auto& b=states[order[j]];
        const auto& d=a.packet->images.detail;
        const auto& e=b.packet->images.detail;
        // A non-terrain draw retains the previous detail binding.
        return !(d && e && d!=e) && a.project() && b.project() && !a.bounds.intersects(b.bounds);
    }
    void optimize(unsigned start,unsigned end,OpaqueStats& stats) {
        // Keep endpoints stable so adjacent runs and pass setup see the
        // same state. Exchange only the two interior ranges [i,j), [j,k).
        unsigned before=0;
        for (unsigned i=start+1;i<end;++i) before+=cost(i-1,i).total();
        stats.before+=before;
        stats.after+=before;
        for (unsigned i=start+1;i+2<end;++i) {
            for (unsigned j=i+1;j+1<end;++j) {
                unsigned k=j+1;
                // Move equal lighting and pipeline states as a block.
                while (k+1<end && !cost(k-1,k).constant && !cost(k-1,k).pipeline) ++k;
                auto old=cost(i-1,i)+cost(j-1,j)+cost(k-1,k);
                auto next=cost(i-1,j)+cost(k-1,i)+cost(j-1,k);
                if (old.total()<=next.total() || old.pipeline<next.pipeline ||
                    old.texture<next.texture || old.constant<next.constant) continue;
                bool safe=true;
                for (unsigned a=i;a<j && safe;++a)
                    for (unsigned b=j;b<k && safe;++b) safe=separate(a,b);
                if (!safe) continue;
                std::rotate(order.begin()+i,order.begin()+j,order.begin()+k);
                ++stats.moves;
                stats.after-=old.total()-next.total();
                stats.pipelines+=old.pipeline-next.pipeline;
                stats.textures+=old.texture-next.texture;
                stats.constants+=old.constant-next.constant;
                break;
            }
        }
    }
public:
    template<class Get>
    void build(unsigned count,Get&& get,OpaqueStats& stats) {
        if (count>capacity) throw std::invalid_argument("Geometry order capacity");
        unsigned start=0;
        for (unsigned i=0;i<count;++i) {
            order[i]=i;
            auto p=get(i);
            if (!p || !eligible(*p)) {
                // A following car body changes both shader and constants
                // regardless of the previous basic surface. It stays fixed
                // and bounds the cost of changing the last static material.
                const bool anchor=start<i && p && p->material.surface.layered &&
                    p->images.base && sameView(*states[start].packet,*p);
                if (anchor) states[i].packet=p;
                optimize(start,i+unsigned(anchor),stats);
                start=i+1;
                continue;
            }
            ++stats.eligible;
            if (start<i && !sameView(*states[start].packet,*p)) {
                optimize(start,i,stats);
                start=i;
            }
            states[i].packet=p;
            states[i].projected=false;
            states[i].bounds.boxes.clear();
        }
        optimize(start,count,stats);
    }
    unsigned operator[](unsigned i) const { return order[i]; }
};
}
