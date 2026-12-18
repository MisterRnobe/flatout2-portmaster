#pragma once
#include "scene_track.h"
#include "offcamera_car_scene.h"
#include "../scene/live.h"

namespace fo2guest {
// Mirror the regular non-instanced node selection in 54CD20 / 54DEB0.
// Return the current LOD's mesh list without changing the guest draw queues.
template<class Read>
bool shadowModel(Read read,uint32_t node,float distance,uint32_t (&range)[2]) {
    uint32_t count=0,forced=0,model=0;
    if (!node || node>UINT32_MAX-0x10f || !std::isfinite(distance) ||
        !read(node+0x108,&count,4) || !count || count>3 || !read(node+0x10c,&forced,4)) return false;
    unsigned lod=0;
    if (forced!=UINT32_MAX) {
        if (forced>=count) return false;
        lod=forced;
    } else for (unsigned i=1;i<count;++i) {
        float threshold;
        if (!read(node+0xf4+8*i,&threshold,4) || !std::isfinite(threshold)) return false;
        if (distance<=threshold) break;
        lod=i;
    }
    return read(node+0xf0+8*lod,&model,4) && model && model<=UINT32_MAX-0x37 &&
           read(model+0x30,range,8) && range[0] && range[1]>range[0] &&
           (range[1]-range[0])%4==0 && (range[1]-range[0])/4<=512;
}

// Before the first native group, the sorted pass list is incomplete.
// Gather pending records before draining the active bucket.
template<class Read>
std::shared_ptr<const fo2scene::ShadowView> shadowView(Read read,uint32_t queues,
        const fo2scene::Matrix& camera,const fo2scene::Lighting& light,
        uint32_t context=0,uint32_t cameraAddress=0,const Track* track=nullptr,
        std::unordered_map<uint32_t,uint8_t>* owners=nullptr,
        fo2scene::Streams* streams=nullptr,const void* (*borrow)(uint32_t,size_t)=nullptr,
        fo2scene::ShadowChecks* checks=nullptr,fo2scene::GatherStats* measurements=nullptr,
        const SceneRecords* pending=nullptr,
        const std::vector<fo2scene::ViewTraversal::Pair>* primary=nullptr) {
    fo2scene::GatherStats scratch;
    auto& stats=measurements ? *measurements : scratch;
    if (!light.valid || (!pending && (!queues || queues>UINT32_MAX-319))) return {};
    fo2scene::Packet casters;
    auto view=std::make_shared<fo2scene::ShadowView>();
    view->projections={fo2scene::sunProjection(camera,light),
                       fo2scene::sunProjection(camera,light,fo2scene::farShadowSpan)};
    size_t bytes=16u<<20, entries=8192, indices=3000000;
    auto add=[&](uint32_t object,const fo2scene::Matrix& world,bool outside) {
        uint32_t material=0,flags=0;
        if (!object || object>UINT32_MAX-51 || !read(object,&material,4) ||
            !basicMaterial(read,material) || (outside && (!read(object+8,&flags,4) || (flags&0x10000)))) return;
        fo2scene::Mesh mesh;
        MeshReuse reuse{streams,borrow};
        if (!readMesh(read,{object,0,0,world},0,mesh,bytes,&reuse)) return;
        bytes-=reuse.matched+mesh.updatedVertices.size()+mesh.updatedIndices.size();
        unsigned count=mesh.strip ? mesh.triangles+2 : mesh.triangles*3;
        if (count>indices) return;
        indices-=count;
        fo2scene::Item item{std::move(mesh),std::move(reuse.vertex),std::move(reuse.index)};
        item.bindBuffers();
        unsigned mask;
        if (checks) {
            mask=checks->select(object,item,view->projections,stats);
        } else {
            if (!item.valid()) return;
            stats.vertices+=item.mesh.vertices;
            stats.indices+=item.count();
            item.staticBox=fo2scene::bounds(item);
            item.bounded=true;
            mask=fo2scene::cascadeMask(item.staticBox,item.mesh.world,view->projections);
        }
        if (!mask) return;
        casters.items.push_back(std::move(item));
        for (unsigned i=0;i<2;++i)
            if (mask&(1u<<i)) view->draws[i].push_back(casters.items.size()-1);
        view->cutouts.push_back(0);
        if (outside) ++view->offscreen;
    };
    auto queued=[&](uint32_t object,uint32_t pose) {
        if (track && !pose && track->lookup.count(object)) return;
        auto world=fo2scene::identity;
        if (!pose || transform(read,pose,world)) add(object,world,false);
    };
    for (unsigned slot=0;slot<20;++slot) {
        if (pending) {
            const auto& bucket=(*pending)[slot];
            if (bucket.size()>entries) continue;
            entries-=bucket.size();
            for (size_t i=0;i<bucket.size();++i) { auto record=bucket[i]; queued(record[0],record[1]); }
            continue;
        }
        uint32_t range[2];
        if (!read(queues+16*slot,range,8)) continue;
        auto lo=range[0],hi=range[1];
        if (!lo || hi<=lo || (hi-lo)%16 || (hi-lo)/16>entries) continue;
        entries-=(hi-lo)/16;
        for (auto p=lo;p<hi;p+=16) {
            uint32_t entry[2];
            if (read(p,entry,8)) queued(entry[0],entry[1]);
        }
    }
    float scale=0;
    if (context && cameraAddress && cameraAddress<=UINT32_MAX-0x11f &&
        read(cameraAddress+0x11c,&scale,4) && std::isfinite(scale) && scale>=0) {
        try {
            auto selection=fo2offcamera::select(context,cameraAddress,read,queues,owners,pending,primary);
            for (auto node:selection.nodes) {
                fo2scene::Matrix world;
                if (!transform(read,node.world,world)) continue;
                float d2=0;
                for (unsigned i=12;i<15;++i) {
                    float d=world[i]-camera[i];
                    d2+=d*d;
                }
                uint32_t range[2];
                if (!shadowModel(read,node.address,std::sqrt(d2)*scale,range)) continue;
                for (auto p=range[0];p<range[1] && entries;p+=4) {
                    --entries;
                    uint32_t object;
                    if (read(p,&object,4)) add(object,world,true);
                }
            }
        } catch (const std::runtime_error&) {
            // An unsupported hierarchy must not drop ordinary visible casters.
            if (owners) owners->clear();
            view->selectionFailed=true;
        }
    }
    if (track) track->shadowTree.visit(track->meshes,view->projections,checks!=nullptr,stats,
                                       [&](const Track::Entry& m,unsigned mask) {
        if (m.item.count()>indices) return;
        if (m.leaf) {
            auto& image=view->leafTextures[m.leaf-1];
            if (!image) image=fo2scene::resources.image(baseColor(read,m.material));
            if (!image) return;
            ++view->foliage;
        }
        indices-=m.item.count();
        ++view->staticCount;
        for (unsigned i=0;i<2;++i)
            if (mask&(1u<<i)) view->draws[i].push_back(casters.items.size());
        casters.items.push_back(m.item);
        view->cutouts.push_back(m.leaf);
    });
    if (casters.items.empty()) return {};
    for (auto& item:casters.items) item.detachBuffers();
    view->items=std::move(casters.items);
    return view;
}
}
