#pragma once
#include "../scene/sector_visibility.h"
#include <algorithm>
#include <cstring>

namespace fo2guest {
struct SectorQuery {
    using Plan=fo2scene::SectorVisibility;
    using Read=bool (*)(uint32_t,void*,size_t);
    struct Table {
        uint32_t reserved,rows,mapping,nodes,unused,offsets,codes,stream;
        uint32_t padding[6];
        Plan::Point lo,hi;
        uint32_t unknown,sectors,groups,extra[3],surfaces;
    };
    static_assert(sizeof(Table)==0x6c && sizeof(Plan::Node)==12);
    Plan plan;
    std::vector<int16_t> mapping;
    std::vector<uint8_t> actual;
    uint32_t world=0,address=0,previous=0;
    bool changed=false,checking=false;
    unsigned visits=0,native=0,compared=0,missing=0,reused=0,changes=0,decoded=0;

    template<class T>
    static bool item(Read read,uint32_t base,uint32_t i,T& out) {
        if (!base || i>(UINT32_MAX-base)/sizeof(T)) return false;
        return read(base+i*sizeof(T),&out,sizeof out);
    }

    bool select(Read read,uint32_t scene,uint32_t camera,bool own) {
        ++visits;
        world=scene;
        uint32_t table,bits;
        changed=false;
        if (!world || world>UINT32_MAX-0x17b || !read(world+0x168,&table,4) ||
            !read(world+0x170,&address,4) || !read(world+0x174,&bits,4) ||
            !read(world+0x178,&previous,4) || !address || !bits || bits%8 || bits>65536) return false;
        plan.mask.assign(bits/8,0);
        plan.sector=previous;
        // A track without a sector file keeps its initial all-visible mask.
        if (!table) {
            ++missing;
            return read(address,plan.mask.data(),plan.mask.size());
        }
        Table t;
        Plan::Point point;
        if (!read(table,&t,sizeof t) || t.surfaces>bits || (t.surfaces+7)/8!=plan.mask.size() ||
            !camera || camera>UINT32_MAX-0x7b || !read(camera+0x70,&point,sizeof point)) return false;
        plan.sector=Plan::outside;
        if (t.nodes && !plan.locate(point,t.lo,t.hi,[&](uint32_t i,Plan::Node& node){
            return item(read,t.nodes,i,node);
        })) return false;
        changed=plan.sector!=previous;
        if (changed) ++changes;
        else {
            ++reused;
            // Verification decodes even a cache hit to check the stored mask.
            if (own) return read(address,plan.mask.data(),plan.mask.size());
        }
        if (plan.sector>=t.sectors) {
            std::fill(plan.mask.begin(),plan.mask.end(),0xff);
            return true;
        }
        int16_t row;
        if (!item(read,t.rows,plan.sector,row)) return false;
        if (row==-1) return true;
        uint32_t start;
        if (row<0 || !item(read,t.offsets,row,start) ||
            !plan.unpack(t.groups,start,
                [&](uint32_t i,uint16_t& code){return item(read,t.codes,i,code);},
                [&](uint32_t i,uint8_t& byte){return item(read,t.stream,i,byte);})) return false;
        mapping.resize(t.surfaces);
        if (!read(t.mapping,mapping.data(),mapping.size()*sizeof(int16_t)) || !plan.expand(mapping)) return false;
        ++decoded;
        return true;
    }

    template<class Writable,class Address>
    bool publish(Writable writable,Address ptr) {
        if (changed) {
            if (!writable(address,plan.mask.size()) || !writable(world+0x178,4)) return false;
            std::memcpy(ptr(address,plan.mask.size()),plan.mask.data(),plan.mask.size());
            std::memcpy(ptr(world+0x178,4),&plan.sector,4);
        }
        ++native;
        return true;
    }
    bool compare(Read read) {
        uint32_t sector;
        actual.resize(plan.mask.size());
        if (!read(world+0x178,&sector,4) || sector!=plan.sector ||
            !read(address,actual.data(),actual.size()) || actual!=plan.mask) return false;
        ++compared;
        return true;
    }
};
}
