#pragma once
#include "scene_visibility.h"
#include "../scene/partition_view.h"

namespace fo2guest {
struct AuxiliaryView {
    using Tree=fo2scene::ViewTraversal;
    SceneVisibility& source;
    explicit AuxiliaryView(SceneVisibility& v):source(v) {}
    Tree tree;
    fo2scene::PartitionView partition;
    uint32_t world=0,output=0,base=0,nodes=0,surfaces=0;
    float scale=0;
    bool split=false,checking=false;
    unsigned mixed=0,partitions=0,empty=0,checks=0,writes=0;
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
        auto read=source.read;
        world=scene;
        output=descriptor;
        split=partitioned;
        uint32_t range[3];
        fo2scene::ViewCamera camera;
        fo2scene::Matrix pose;
        fo2scene::ViewCamera::Lens lens;
        if (!world || world>UINT32_MAX-0x17b || !address || address>UINT32_MAX-0x10b ||
            !output || !read(output,range,sizeof range) || range[0]!=range[1] ||
            !range[1] || range[2]<=range[1] || range[2]-range[1]>65536 ||
            !read(address+0x80,&pose,sizeof pose) || !read(address+0xf0,&lens,sizeof lens)) return false;
        std::memcpy(&scale,&parameter,4);
        if (split) lens.farZ=scale;
        if (!camera.frustum(pose,lens)) return false;
        base=range[1];
        tree.capacity=(range[2]-base)/8;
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

    // Validate all destinations before publishing the list to its guest consumer.
    template<class Writable,class Address>
    bool finish(bool own,Writable writable,Address ptr) {
        if (!traverse()) return false;
        uint32_t end=base+uint32_t(tree.visible.size()*8);
        auto transfer=[&](uint32_t a,const void* bytes,size_t size,bool commit) {
            if (!size) return true;
            if (!own) return writable(a,size) && !std::memcmp(ptr(a,size),bytes,size);
            if (!commit) return writable(a,size);
            std::memcpy(ptr(a,size),bytes,size);
            return true;
        };
        for (int pass=0;pass<=(own?1:0);++pass) {
            if (!transfer(world+0x70,&tree.planes,sizeof tree.planes,pass) ||
                !transfer(world+0xd0,&tree.absolute,sizeof tree.absolute,pass) ||
                !transfer(0x8d8180,&output,4,pass) ||
                !transfer(base,tree.visible.data(),end-base,pass)) return false;
            for (size_t i=0;i<partition.depths.size();++i)
                if (!transfer(tree.visible[i].object,&partition.depths[i],4,pass)) return false;
            if (!transfer(output,&end,4,pass)) return false;
        }
        ++(own?writes:checks);
        pairs+=tree.visible.size();
        depths+=partition.depths.size();
        return true;
    }
};
}
