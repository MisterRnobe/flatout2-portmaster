#pragma once
#include "instance_audit.h"
#include "tree_audit.h"
#include "vehicle_audit.h"
#include "primary_queue_audit.h"
#include "scene_track.h"
#include <cstdio>

namespace fo2guest {
struct TrackAudit {
    InstanceAudit instances;
    TreeAudit foliage;
    VehicleAudit vehicles;
    PrimaryQueueAudit primary;
    uint32_t surfaceBase=0,surfaceCount=0;
    struct Counts {
        uint64_t surfaces=0,visible=0,queued=0,shared=0,duplicates=0;
    } groups[2];
    uint64_t views=0,invalid=0,skipped=0,mismatches=0,wrongKeys=0,other[20]{};
    std::vector<uint8_t> seen;

    std::vector<uint32_t> byObject;
    // 005A5460 consumes 36-byte records from the track's static table.
    // Read every entry, including materials outside the resident opaque subset.
    template<class Read>
    bool gather(Read read,Track& track,NodeMirror& mirror,const fo2scene::Matrix& projection) {
        auto& view=mirror.view;
        uint32_t base,count,length;
        if (!track.owner || !read(track.owner+0x120,&base,4) || !read(track.owner+0x170,&count,4) ||
            count>track.count || base<4 || base>UINT32_MAX-36*count ||
            !read(base-4,&length,4) || length!=count) return false;
        surfaceBase=base;
        surfaceCount=count;
        byObject.assign(track.count,UINT32_MAX);
        for (uint32_t i=0;i<count;++i) {
            struct Record { uint32_t type,flags,object; float center[3],half[3]; } rec;
            static_assert(sizeof(Record)==36);
            if (!read(base+i*36,&rec,sizeof rec) || rec.type!=0x67d558 ||
                rec.object<track.base || (rec.object-track.base)%52) return false;
            auto id=(rec.object-track.base)/52;
            uint32_t header[3];
            if (id>=track.count || byObject[id]!=UINT32_MAX || !read(rec.object,header,12)) return false;
            fo2scene::TrackSurface surface;
            surface.mesh=mirror.handle(rec.object);
            surface.material=mirror.handle(header[0]);
            surface.slot=header[2]&255;
            if (surface.slot>=20 || !surface.project(rec.center,rec.half,header[2]>>31,view.camera,projection))
                return false;
            byObject[id]=uint32_t(view.surfaces.size());
            view.surfaces.push_back(surface);
        }
        const auto& selection=track.select(view.camera,projection);
        skipped+=selection.skipped;
        for (size_t i=0;i<track.meshes.size();++i) {
            const auto& m=track.meshes[i];
            mismatches+=selection.visible[i]!=visibleBox(m.box,view.camera,projection);
            if (!m.tree) continue;
            auto id=(m.object-track.base)/52;
            if (id>=track.count || byObject[id]!=UINT32_MAX) return false;
            byObject[id]=uint32_t(view.surfaces.size());
            view.surfaces.push_back({mirror.handle(m.object),mirror.handle(m.material),
                                     10u+m.leaf,0,m.box,true,bool(selection.visible[i])});
        }
        return true;
    }

    // Build without observing any guest draws. The original traversal
    // supplies ordering and flags, while the host owns all record data.
    template<class Read>
    bool produce(Read read,uint32_t context,uint16_t control,Track& track,NodeMirror& mirror,
                 const fo2scene::Matrix& projection) {
        auto& view=mirror.view;
        mirror.counted=true;
        if (!Track::validProjection(projection) || !read(mirror.queues,mirror.inventorySlots.data(),sizeof mirror.inventorySlots)
            || !primary.emptyInput(mirror.inventorySlots)) return false;
        view.complete=true;
        return instances.gather(read,context,mirror) && foliage.gather(read,context,control,mirror) &&
            foliage.plan.build(view.foliage,view.camera,view.scale) && vehicles.gather(read,mirror) &&
            gather(read,track,mirror,projection) &&
            primary.assemble(mirror,surfaceBase,surfaceCount,foliage.plan,vehicles.plan) && primary.publish(mirror);
    }

    template<class Read>
    void compare(Read read,Track& track,NodeMirror& mirror,const fo2scene::Matrix& projection) {
        auto& view=mirror.view;
        if (!view.complete || !Track::validProjection(projection) || !gather(read,track,mirror,projection)) {
            view.surfaces.clear();
            ++invalid;
            return;
        }
        ++views;
        seen.assign(view.surfaces.size(),0);
        for (auto& m:view.surfaces) {
            ++groups[m.tree].surfaces;
            groups[m.tree].visible+=m.visible;
        }
        for (size_t slot=0;slot<view.buckets.size();++slot) {
            for (auto& draw:view.buckets[slot]) {
                if (draw.node!=UINT32_MAX || draw.projection!=UINT32_MAX || (slot>=13 && draw.tree!=UINT32_MAX)) continue;
                auto offset=mirror.addresses[draw.mesh-1]-track.base;
                if (offset%52 || offset/52>=track.count || byObject[offset/52]==UINT32_MAX) {
                    ++other[slot];
                    continue;
                }
                auto i=byObject[offset/52];
                const auto& m=view.surfaces[i];
                if (slot!=m.slot || draw.world!=fo2scene::identity || draw.material!=m.material) {
                    ++other[slot];
                    continue;
                }
                draw.surface=i;
                if (!m.tree && (draw.depthKey!=m.depthKey || draw.flags)) ++wrongKeys;
                auto& g=groups[m.tree];
                if (seen[i]) { ++g.duplicates; continue; }
                seen[i]=1;
                ++g.queued;
                g.shared+=m.visible;
            }
        }
    }
    void report() const {
        std::fprintf(stderr,"[FO2 SELECTION] views=%llu invalid=%llu skipped=%llu mismatches=%llu wrongKeys=%llu\n",
                     views,invalid,skipped,mismatches,wrongKeys);
        instances.report();
        foliage.report();
        vehicles.report();
        primary.report();
        for (auto& g:groups)
            std::fprintf(stderr,"[FO2 TRACK VIEW] kind=%s surfaces=%llu visible=%llu queued=%llu shared=%llu duplicates=%llu\n",
                         &g==groups ? "track" : "trees",g.surfaces,g.visible,g.queued,g.shared,g.duplicates);
        for (unsigned i=0;i<20;++i)
            if (other[i]) std::fprintf(stderr,"[FO2 OTHER] slot=%u records=%llu\n",i,other[i]);
    }
};
}
