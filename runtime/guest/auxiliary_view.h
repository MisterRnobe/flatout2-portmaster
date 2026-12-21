#pragma once
#include "scene_visibility.h"
#include "scene_sort.h"
#include "../scene/partition_view.h"

namespace fo2guest {
struct AuxiliaryView {
    using Tree=fo2scene::ViewTraversal;
    SceneVisibility& source;
    explicit AuxiliaryView(SceneVisibility& v):source(v) {}
    Tree tree;
    fo2scene::PartitionView partition;
    uint32_t world=0,nodes=0,surfaces=0;
    float scale=0;
    bool split=false,active=false;
    unsigned mixed=0,partitions=0,empty=0,completed=0;
    unsigned long long pairs=0,depths=0;

    bool node(uint32_t index,uint32_t& axis,float& value) {
        uint32_t word;
        if (!SectorQuery::item(source.read,nodes,index-1,word)) return false;
        axis=word&3;
        std::memcpy(&value,&word,4);
        return true;
    }
    bool leaf(uint32_t index,Tree::Surface& s,bool& enabled) {
        uint32_t word;
        if (!SectorQuery::item(source.read,nodes,index-1,word)) return false;
        uint32_t offset=word&~3u;
        return surfaces && offset<=UINT32_MAX-surfaces && source.surface(surfaces+offset,s,enabled);
    }
    bool prepare(uint32_t scene,uint32_t address,uint32_t descriptor,uint32_t parameter,bool partitioned) {
        if (active) return false;
        auto read=source.read;
        world=scene;

        split=partitioned;
        uint32_t range[3];
        fo2scene::ViewCamera camera;
        fo2scene::Matrix pose;
        fo2scene::ViewCamera::Lens lens;
        if (!world || world>UINT32_MAX-0x17b || !address || address>UINT32_MAX-0x10b ||
            !descriptor || !read(descriptor,range,sizeof range) || range[0]!=range[1] ||
            !range[1] || range[2]<=range[1] || range[2]-range[1]>65536 ||
            !read(address+0x80,&pose,sizeof pose) || !read(address+0xf0,&lens,sizeof lens)) return false;
        std::memcpy(&scale,&parameter,4);
        if (split) lens.farZ=scale;
        if (!camera.frustum(pose,lens)) return false;
        tree.capacity=(range[2]-range[1])/8;
        tree.planes=camera.planes;
        tree.absolute=camera.absolute;
        tree.visible.clear();
        tree.nodes=0;
        partition.depths.clear();
        return true;
    }
    bool traverse() {
        auto read=source.read;
        if (source.sectors.world!=world) return false;
        if (split) {
            fo2scene::PartitionView::Point lo,hi;
            return read(world+0x130,&nodes,4) && read(world+0x134,&surfaces,4) &&
                   read(world+0x140,&lo,sizeof lo) && read(world+0x14c,&hi,sizeof hi) &&
                   partition.walk(tree,*this,lo,hi);
        }
        uint32_t root;
        return read(world+0x15c,&root,4) && tree.fixed(source,root) &&
               read(world+0x28,&root,4) && tree.moving(source,root,scale);
    }

    // 595000 sorted pointers after storing depth on each object. If a
    // surface occurs twice, both entries observe the last depth written.
    std::unordered_map<uint32_t,uint32_t> keys;
    std::vector<uint32_t> ordered;
    bool orderPartition() {
        if (partition.depths.size()!=tree.visible.size()) return false;
        keys.clear();
        ordered.clear();
        for (size_t i=0;i<tree.visible.size();++i) {
            uint32_t bits;
            std::memcpy(&bits,&partition.depths[i],4);
            const auto object=tree.visible[i].object;
            keys[object]=SceneSort::depthKey(bits);
            ordered.push_back(object);
        }
        std::stable_sort(ordered.begin(),ordered.end(),[&](uint32_t a,uint32_t b){
            return keys.at(a)>keys.at(b);
        });
        return true;
    }

    // The calling reader borrows these arrays synchronously. A nested
    // query must never invalidate a pointer held across an object callback.
    bool acquire(const void*& data,uint32_t& count) {
        if (active || !traverse() || (split && !orderPartition())) return false;
        count=uint32_t(tree.visible.size());
        data=split ? static_cast<const void*>(ordered.data()) : tree.visible.data();
        active=true;
        return true;
    }
    bool complete(uint32_t used) {
        if (!active || used!=tree.visible.size()) return false;
        active=false;
        ++completed;
        pairs+=used;
        if (split) depths+=used;
        return true;
    }
};
}
