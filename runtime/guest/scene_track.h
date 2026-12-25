#pragma once
#include "../host/frame_pipeline.h"
#include "../host/scene_repeat.h"
#include "track_bindings.h"
#include "scene_records.h"
#include "../scene/track_selection.h"
#include "../scene/shadow_gather.h"
#include "../scene/foliage.h"
#include <unordered_map>
#include <algorithm>
#include <chrono>

namespace fo2guest {
inline bool nativeTrees() {
    static const char* mode=std::getenv("FO2_SCENE_TREES");
    return !mode || std::strcmp(mode,"0");
}

using fo2scene::visibleBox;

struct Track {
    static bool validProjection(const fo2scene::Matrix& p) {
        return p[0]>0 && p[5]>0 && std::abs(p[11])==1 && p[15]==0;
    }
    struct Entry {
        uint32_t object,material;
        uint8_t leaf;
        bool tree;
        fo2scene::Bounds box;
        fo2scene::Item item;
    };
    uint32_t owner=0,base=0,count=0;
    std::vector<Entry> meshes;
    fo2scene::ShadowTree shadowTree;
    float ground=0;
    fo2scene::TrackSelection selection;
    // The table and spatial index are immutable until prepare replaces this
    // Track. Auxiliary passes may supply a different projection mid-frame.
    const fo2scene::TrackSelection& select(const fo2scene::Matrix& camera,const fo2scene::Matrix& projection) {
        if (selection.visible.size()!=meshes.size() || selection.camera!=camera || selection.projection!=projection) {
            FO2_PIPE_SCOPE(Selection);
            selection.select(meshes,shadowTree,camera,projection);
        }
        return selection;
    }
    std::vector<uint32_t> submitted;
    uint32_t generation=0;
    std::unordered_map<uint32_t,size_t> lookup;
    std::unordered_map<uint32_t,fo2scene::Snapshot> buffers;
    bool current() const {
        for (auto& pair:buffers)
            if (fo2scene::resources.get(pair.first,pair.second->index)!=pair.second) return false;
        return !buffers.empty();
    }

    // 579594 stores the track at environment+1804. Its geometry table at
    // +110 owns the surface array, bounded static records and tree materials.
    template<class Read> void prepare(Read read,uint32_t context,fo2content::Pack* pack=nullptr,bool verify=false) {
        uint32_t ref=0,track=0,h[28]{},length=0;
        if (!context || context>UINT32_MAX-0x1a7 || !read(context+0x1a4,&ref,4) ||
            ref<=48 || ref-48>UINT32_MAX-0x1807 || !read(ref-48+0x1804,&track,4) ||
            !track || track>UINT32_MAX-0x17f || !read(track+0x110,h,sizeof h) ||
            h[0]!=ref-48 || h[1]!=0x20001 || !h[23] || h[23]>65536 || h[3]<4 ||
            h[3]>UINT32_MAX-h[23]*52 || !read(h[3]-4,&length,4) || length!=h[23]) {
            *this={}; return;
        }
        if (owner==track && base==h[3] && count==length && current()) return;
#ifdef FO2_GLES2
        if (fo2host::repeat::enabled()) {
            auto& profile=fo2host::repeat::game();
            ++profile.builds;
            profile.invalidate();
        }
#endif
        *this={};
        owner=track; base=h[3]; count=length;
        using Clock=std::chrono::steady_clock;
        const bool trace=pack && std::getenv("FO2_CONTENT_TRACE");
        auto stamp=[&] { return trace ? Clock::now() : Clock::time_point{}; };
        const auto start=stamp();
        TrackBindings cooked(pack,read,base,length,h[24]);
        unsigned native=0,compared=0;
        std::vector<bool> fixed(cooked && !verify ? 0 : length);
        uint32_t n=0;
        if ((!cooked || verify) && h[4]>=4 && h[24]<=length && h[4]<=UINT32_MAX-36*h[24] &&
            read(h[4]-4,&n,4) && n==h[24]) {
            for (unsigned i=0;i<n;++i) {
                uint32_t rec[3];
                if (read(h[4]+36*i,rec,12) && rec[0]==0x67d558 && rec[2]>=base &&
                    (rec[2]-base)%52==0 && (rec[2]-base)/52<length)
                    fixed[(rec[2]-base)/52]=true;
            }
        }
        for (unsigned i=0;i<length;++i) {
            if (cooked && verify && fixed[i]!=(i<h[24]))
                throw std::runtime_error("FTG1 static membership mismatch");
            uint32_t object=base+52*i,header[13],shader=0;
            if (!read(object,header,sizeof header) || header[1] || !header[0] ||
                header[0]>UINT32_MAX-147 || !read(header[0]+140,&shader,4)) continue;
            uint32_t mat=header[0];
            bool trunk=shader==19 && mat==h[15];
            uint8_t leaf=shader==20 ? (mat==h[17]?1:mat==h[18]?2:0) : 0;
            bool tree=trunk || leaf;
            if (tree) {
                if (!nativeTrees() || header[3]!=0x142 || header[4]!=24 || !baseColor(read,mat)) continue;
            } else if (!(cooked ? i<h[24] : fixed[i]) || !basicMaterial(read,mat) || (header[2]&0xff)!=0) continue;
            fo2scene::Item item{};
            bool prepared=cooked.bind(read,i,header,item);
            if (!prepared || verify) {
                fo2scene::Item legacy{};
                auto& mesh=legacy.mesh;
                bool valid=readMesh(read,{object,0,0,fo2scene::identity},0,mesh,0) && mesh.vb && mesh.ib;
                if (valid) {
                    legacy.vertex=fo2scene::resources.get(mesh.vb,false);
                    legacy.index=fo2scene::resources.get(mesh.ib,true);
                    valid=legacy.vertex && legacy.index && !legacy.vertex->dynamic &&
                          !legacy.index->dynamic && legacy.valid();
                }
                if (!valid) {
                    if (prepared) throw std::runtime_error("FTG1 unexpected track draw");
                    continue;
                }
                legacy.staticBox=fo2scene::bounds(legacy);
                if (prepared) {
                    if (item.vertex!=legacy.vertex || item.index!=legacy.index ||
                        item.mesh.base!=mesh.base || item.mesh.minimum!=mesh.minimum ||
                        item.mesh.start!=mesh.start || item.mesh.strip!=mesh.strip ||
                        item.mesh.vertices!=mesh.vertices || item.mesh.triangles!=mesh.triangles ||
                        item.mesh.stride!=mesh.stride || item.mesh.uvOffset!=mesh.uvOffset ||
                        std::memcmp(&item.staticBox,&legacy.staticBox,sizeof(item.staticBox)))
                        throw std::runtime_error("FTG1 track geometry mismatch");
                    ++compared;
                } else {
                    item=std::move(legacy);
                }
            }
            native+=prepared;
            buffers.emplace(item.mesh.vb,item.vertex);
            buffers.emplace(item.mesh.ib,item.index);
            lookup.emplace(object,meshes.size());
            item.bounded=true;
            meshes.push_back({object,mat,leaf,tree,item.staticBox,std::move(item)});
        }
        submitted.resize(meshes.size());
        const auto bound=stamp();
        const bool spatial=cooked && native==meshes.size() && shadowTree.restore(
            meshes,length,cooked.spatial(),[&](const Entry& m) { return (m.object-base)/52; },ground,verify);
        const auto restored=stamp();
        if (!spatial || verify) {
            fo2scene::ShadowTree reference;
            (spatial ? reference : shadowTree).build(meshes);
            // Reject isolated geometry below the track when placing fog.
            std::vector<float> heights;
            for (auto& m:meshes)
                if (std::isfinite(m.box.lo[1])) heights.push_back(m.box.lo[1]);
            if (!heights.empty()) {
                auto low=heights.begin()+heights.size()/4;
                std::nth_element(heights.begin(),low,heights.end());
                if (spatial && ground!=*low) throw std::runtime_error("FSP1 ground mismatch");
                ground=*low;
            }
        }
        if (trace) {
            auto us=[](Clock::duration d) -> long long {
                return std::chrono::duration_cast<std::chrono::microseconds>(d).count();
            };
            std::fprintf(stderr,"[FO2 TRACK] format=FTG1 found=%d surfaces=%u eligible=%zu native=%u compared=%u\n",
                         int(bool(cooked)),length,meshes.size(),native,compared);
            std::fprintf(stderr,"[FO2 TRACK INDEX] spatial=%d bind_us=%lld restore_us=%lld build_us=%lld ground=%.6f\n",
                         int(spatial),us(bound-start),us(restored-bound),us(stamp()-restored),ground);
        }
    }

    template<class Read> bool trees(Read read,uint32_t begin,uint32_t end,uint32_t slot,
                                  uint32_t material,fo2scene::Packet& packet,
                                  const SceneBucket* native=nullptr) {
        if (!native && (!begin || end<=begin || (end-begin)%16)) return false;
        const size_t count=native ? native->size() : (end-begin)/16;
        if (!count || count>8192 || slot<10 || slot>12 || !material) return false;
        packet.material.baseColor=baseColor(read,material);
        if (!packet.material.baseColor) return false;
        packet.material.tree=true;
        packet.material.cutout=slot!=10;
        packet.material.surface.environment=packet.material.cutout ? fo2scene::Environment::Leaf :
            fo2scene::Environment::Bark;
        if (++generation==0) {
            std::fill(submitted.begin(),submitted.end(),0);
            ++generation;
        }
        const auto& mask=select(packet.camera,packet.projection).visible;
        for (size_t i=0;i<count;++i) {
            uint32_t e[2];
            if (native) {
                e[0]=(*native)[i][0];
                e[1]=(*native)[i][1];
            } else if (!read(begin+16*i,e,8)) return false;
            if (e[1]) return false;
            auto it=lookup.find(e[0]);
            if (it==lookup.end()) return false;
            auto& m=meshes[it->second];
            if (!m.tree || m.material!=material || m.leaf!=slot-10) return false;
            submitted[it->second]=generation;
            if (mask[it->second]) packet.items.push_back(m.item);
        }
        // All records can be valid but outside the frustum.
        return true;
    }
    // Called after validating the tree queue. Only fill the distant band
    // using the same immutable meshes, material and camera as that queue.
    size_t extendTrees(uint32_t slot,uint32_t material,fo2scene::Packet& packet) {
        if (slot<10 || slot>12 || !generation || packet.items.empty()) return 0;
        fo2scene::FoliageBatch batch;
        size_t extra=0;
        const float nearLimit=slot==12 ? 90.f : 175.f;
        const float farLimit=slot==12 ? 165.f : 300.f;
        for (auto i:select(packet.camera,packet.projection).indices) {
            auto& m=meshes[i];
            if (!m.tree || m.leaf!=slot-10 || submitted[i]==generation || m.material!=material) continue;
            float x=.5f*(m.box.lo[0]+m.box.hi[0])-packet.camera[12];
            float z=.5f*(m.box.lo[2]+m.box.hi[2])-packet.camera[14];
            float d=x*x+z*z;
            if (!(d>=nearLimit*nearLimit && d<farLimit*farLimit)) continue;
            batch.append(packet,m.item);
            ++extra;
            submitted[i]=generation;
        }
        return extra;
    }
};
}
