#pragma once
#include "../scene/view_traversal.h"
#include "../scene/view_camera.h"
#include "ground_query.h"
#include "moving_index.h"
#include "sector_query.h"
#include <cstdio>
#include <cstring>

namespace fo2guest {
struct SceneVisibility {
    using Tree=fo2scene::ViewTraversal;
    static_assert(sizeof(Tree::Pair)==8 && sizeof(Tree::Branch)==32 && sizeof(Tree::Surface)==32 &&
                  sizeof(Tree::Cell)==32 && sizeof(Tree::Sphere)==36);
    using Read=bool (*)(uint32_t,void*,size_t);
    Tree tree;
    MovingIndex index;
    SectorQuery sectors;
    unsigned auxiliary=0;
    Read read=nullptr;
    uint32_t descriptor=0,world=0,begin=0;
    size_t split=0;
    bool published=false;
    unsigned views=0,native=0;
    unsigned long long fixedCount=0,movingCount=0,visited=0,masked=0;

    fo2scene::ViewCamera camera;
    bool prepared=false;
    unsigned cameras=0;

    bool prepare(Read reader,uint32_t context,uint32_t address,const fo2scene::Matrix& pose) {
        read=reader;
        uint32_t viewport;
        int32_t pixels;
        float fov;
        fo2scene::ViewCamera::Lens lens;
        static_assert(sizeof(lens)==28);
        if (!address || address>UINT32_MAX-0x117 || !read(context+0x1a4,&world,4) ||
            !world || world>UINT32_MAX-0x177 || !read(0x8da718,&viewport,4) ||
            !viewport || viewport>UINT32_MAX-15 || !read(viewport+12,&pixels,4) ||
            !read(address+0xf0,&lens,sizeof lens) || !read(address+0x114,&fov,4) ||
            !camera.prepare(pose,lens,pixels,fov)) return false;
        prepared=true;
        ++cameras;
        return true;
    }
    uint32_t completed=0,formats=0;
    unsigned long long hits=0;
    bool ground(uint32_t source,uint32_t world,uint32_t map,uint16_t control,uint16_t& result) {
        ++queries;
        GroundQuery query;
        if (!query.trace(read,source,world,map,control,result)) return false;
        formats|=query.formats;
        hits+=query.probe.hit;
        return true;
    }
    unsigned long long dispatched=0,flagged=0,queries=0;
    struct Flags { uint32_t source=0,value=0; bool dirty=false; };
    // 004CA210 selects a per-node or per-instance flag source. A missing
    // source leaves the destination untouched, including its low bits.
    bool flags(uint32_t node,Flags& out) const {
        uint32_t kind;
        if (!node || node>UINT32_MAX-0x113 || !read(node+4,&kind,4)) return false;
        if (kind!=1 && kind!=6) return true;
        if (!read(node+(kind==1 ? 0x110 : 0x18),&out.source,4)) return false;
        if (!out.source) return true;
        uint8_t bytes[3];
        if (!read(out.source,bytes,3)) return false;
        out.dirty=bytes[0]!=0;
        out.value=1u | uint32_t(bytes[1])<<16 | uint32_t(bytes[2])<<24;
        return true;
    }

    bool branch(uint32_t a,Tree::Branch& b) { return read(a,&b,sizeof b); }
    bool cell(uint32_t a,Tree::Cell& c) { return read(a,&c,sizeof c); }
    bool sphere(uint32_t a,Tree::Sphere& s) { return read(a,&s,sizeof s); }
    bool surface(uint32_t a,Tree::Surface& s,bool& enabled) {
        const auto& mask=sectors.plan.mask;
        if (!read(a,&s,sizeof s) || s.bit/8>=mask.size()) return false;
        enabled=(mask[s.bit/8]>>(s.bit%8))&1;
        return true;
    }

    bool start(Read reader,uint32_t scene,uint32_t output) {
        read=reader;
        world=scene;
        descriptor=output;
        ++views;
        uint32_t range[3],root;
        if (!world || world>UINT32_MAX-0x177 || !read(descriptor,range,sizeof range) ||
            !range[1] || range[0]!=range[1] || range[2]<=range[1] || range[2]-range[1]>65536 ||
            !read(world+0x15c,&root,4) || sectors.world!=world) return false;
        tree.planes=camera.planes;
        tree.absolute=camera.absolute;
        begin=range[1];
        tree.capacity=(range[2]-begin)/sizeof(Tree::Pair);
        if (!tree.fixed(*this,root)) return false;
        split=tree.visible.size();
        return index.plan(read,world);
    }
    bool updated(uint32_t scene,float scale) {
        uint32_t root;
        if (scene!=world || !read(world+0x28,&root,4) || !tree.moving(*this,root,scale)) return false;
        fixedCount+=split;
        movingCount+=tree.visible.size()-split;
        visited+=tree.nodes;
        masked+=tree.masked;
        return true;
    }
    void report() const {
        std::fprintf(stderr,"[FO2 VISIBILITY] views=%u native=%u static=%llu moving=%llu visited=%llu masked=%llu dispatched=%llu flagged=%llu queries=%llu completed=%u hits=%llu formats=%u cameras=%u auxiliary=%u indexPlans=%u indexWrites=%u dirtyViews=%u refitted=%llu vacant=%llu spheres=%llu sectors=%u sectorNative=%u missing=%u reused=%u changes=%u decoded=%u\n",
            views,native,fixedCount,movingCount,visited,masked,dispatched,flagged,queries,completed,hits,formats,
            cameras,
            auxiliary,index.planned,index.published,index.dirtyViews,index.refitted,index.empty,index.spheres,
            sectors.visits,sectors.native,sectors.missing,sectors.reused,sectors.changes,sectors.decoded);
    }
};
}
