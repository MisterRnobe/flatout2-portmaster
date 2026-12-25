#pragma once
#include "../host/frame_pipeline.h"
#include "instance_audit.h"
#include "tree_audit.h"
#include "vehicle_audit.h"
#include "primary_queue_audit.h"
#include "scene_track.h"
#include <cstdio>
#include <cstdlib>
#if defined(FO2_GLES2) && defined(__ARM_NEON)
#include "box_profile.h"
#endif

namespace fo2guest {
struct TrackAudit {
    InstanceAudit instances;
    TreeAudit foliage;
    VehicleAudit vehicles;
    PrimaryQueueAudit primary;
    uint32_t surfaceBase=0,surfaceCount=0;
    std::vector<uint32_t> byObject;
    // 005A5460 consumes 36-byte records from the track's static table.
    // The full audit also covers off-camera entries. For the primary pass
    // only traversal indices are consumed. Keep their original table offsets
    // so duplicate visits still emit duplicate draws in the original order.
    template<class Read>
    bool gather(Read read,Track& track,NodeMirror& mirror,const fo2scene::Matrix& projection,bool visitedOnly=false) {
        auto& view=mirror.view;
        uint32_t base,count,length;
        if (!track.owner || !read(track.owner+0x120,&base,4) || !read(track.owner+0x170,&count,4) ||
            count>track.count || base<4 || base>UINT32_MAX-36*count ||
            !read(base-4,&length,4) || length!=count) return false;
        surfaceBase=base;
        surfaceCount=count;
        byObject.assign(track.count,UINT32_MAX);
        auto load=[&](uint32_t i) {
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
            if (surface.slot>=20 ||
                !surface.projectDepth(rec.center,rec.half,header[2]>>31,view.camera)) return false;
            byObject[id]=i;
            if (visitedOnly) view.surfaces[i]=surface;
            else {
                surface.visible=visibleBox(surface.box,view.camera,projection);
                view.surfaces.push_back(surface);
            }
            return true;
        };
        if (visitedOnly) {
            view.surfaces.assign(count,{});
            for (auto v:mirror.traversal) {
                if (v.type!=0x67d558) continue;
                if (v.node<base || (v.node-base)%36) return false;
                const auto i=(v.node-base)/36;
                if (i>=count || (!view.surfaces[i].mesh && !load(i))) return false;
            }
            // TreePlan supplies tree draws. Static packet culling calls
            // Track::select on demand with its own camera and projection.
            return true;
        }
        for (uint32_t i=0;i<count;++i) if (!load(i)) return false;
#if defined(FO2_GLES2) && defined(__ARM_NEON)
        profileBoxes(view.surfaces,view.camera,projection);
#endif
        FO2_PIPE_SCOPE(Selection);
        const auto& selection=track.select(view.camera,projection);
        for (size_t i=0;i<track.meshes.size();++i) {
            const auto& m=track.meshes[i];
            if (!m.tree) continue;
            auto id=(m.object-track.base)/52;
            if (id>=track.count || byObject[id]!=UINT32_MAX) return false;
            byObject[id]=uint32_t(view.surfaces.size());
            view.surfaces.push_back({mirror.handle(m.object),mirror.handle(m.material),
                                     10u+m.leaf,0,m.box,true,bool(selection.visible[i])});
        }
        return true;
    }

    // The native walk supplies order and flags before the first sorter.
    template<class Read>
    bool produce(Read read,uint32_t context,uint16_t control,Track& track,NodeMirror& mirror,
                 const fo2scene::Matrix& projection) {
        auto& view=mirror.view;
        mirror.counted=true;
        if (!Track::validProjection(projection)) return false;
        { FO2_PIPE_SCOPE(Instances); if (!instances.gather(read,context,mirror)) return false; }
        { FO2_PIPE_SCOPE(Foliage); if (!foliage.gather(read,context,control,mirror)) return false; }
        { FO2_PIPE_SCOPE(Foliage); if (!foliage.plan.build(view.foliage,view.camera,view.scale)) return false; }
        { FO2_PIPE_SCOPE(Vehicles); if (!vehicles.gather(read,mirror)) return false; }
#if defined(FO2_GLES2)
        static const bool normal=!std::getenv("FO2_BOX_PROFILE") && !std::getenv("FO2_FULL_SURFACES");
        bool visitedOnly=normal;
        if (fo2host::pipeline::enabled()) {
            auto& profile=fo2host::pipeline::local();
            static const bool alternate=std::getenv("FO2_SURFACE_AB")!=nullptr;
            const auto phase=profile.nextFrame%4;
            if (alternate) visitedOnly=phase==1 || phase==2;
            profile.sparse=int(visitedOnly);
        }
#else
        constexpr bool visitedOnly=false;
#endif
        {
            FO2_PIPE_SCOPE(Surfaces);
            if (!gather(read,track,mirror,projection,visitedOnly)) return false;
        }
        { FO2_PIPE_SCOPE(Assembly); if (!primary.assemble(mirror,surfaceBase,surfaceCount,foliage.plan,vehicles.plan)) return false; }
        { FO2_PIPE_SCOPE(Publish); if (!primary.publish(mirror)) return false; }
#ifdef FO2_GLES2
        // Check before the measured window. Handles are local to each
        // mirror, so compare the resolved draws in every slot.
        if (visitedOnly && fo2host::pipeline::enabled()) {
            static thread_local unsigned checked=0;
            if (checked<32) {
                NodeMirror reference=mirror;
                reference.view.surfaces.clear();
                TrackAudit full;
                if (!full.gather(read,track,reference,projection) ||
                    !full.primary.assemble(reference,surfaceBase,surfaceCount,foliage.plan,vehicles.plan) ||
                    !full.primary.publish(reference)) return false;
                for (unsigned i=0;i<primary.records.size();++i) {
                    const auto& a=primary.records[i];
                    const auto& b=full.primary.records[i];
                    if (a.size()!=b.size()) return false;
                    for (size_t j=0;j<a.size();++j) if (a[j]!=b[j]) return false;
                }
                if (++checked==32)
                    std::fprintf(stderr,"[PIPE SURFACES] verified=%u slots=20 table=%u\n",checked,surfaceCount);
            }
        }
#endif
        primary.bypassed[4]+=view.projections.size();
        return true;
    }
};
}
