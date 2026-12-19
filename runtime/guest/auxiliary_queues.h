#pragma once
#include "auxiliary_view.h"
#include "../scene/track_selection.h"

namespace fo2guest {
// 596110 uses a separate queue set for the mixed auxiliary view. The
// downstream passes still consume the 16-byte records in guest memory.
struct AuxiliaryQueues {
    using Record=std::array<uint32_t,4>;
    static_assert(sizeof(Record)==16);
    struct Bucket {
        uint32_t begin=0,limit=0;
        std::vector<Record> records;
    };
    std::array<Bucket,20> buckets;
    unsigned long long objects=0,submitted=0,attempted=0,dropped=0;

    bool append(unsigned slot,Record record) {
        if (slot>=buckets.size()) return false;
        auto& b=buckets[slot];
        ++attempted;
        if (b.records.size()<(b.limit-b.begin)/16) b.records.push_back(record);
        else ++dropped;
        return true;
    }

    bool build(const AuxiliaryView& view,uint32_t camera,uint32_t queues) {
        if (!view.active || view.split || !queues || queues>UINT32_MAX-319 ||
            !camera || camera>UINT32_MAX-0x11f) return false;
        auto read=view.source.read;
        fo2scene::Matrix pose;
        float scale;
        if (!read(camera+0x80,&pose,sizeof pose) || !read(camera+0x11c,&scale,4)) return false;
        for (unsigned i=0;i<buckets.size();++i) {
            auto& b=buckets[i];
            uint32_t range[3];
            if (!read(queues+i*16,range,12) || range[2]<range[0] ||
                (range[2]-range[0])%16 || (!range[0] && range[2])) return false;
            b.begin=range[0];
            b.limit=range[2];
            b.records.clear();
        }
        for (auto item:view.tree.visible) {
            uint32_t node=item.object,h[2];
            if (!node || node>UINT32_MAX-0x4b || !read(node,h,8)) return false;
            switch (h[1]) {
            case 11: { // 5A5460, static track surface
                uint32_t mesh,flags;
                float box[6];
                fo2scene::TrackSurface surface;
                if (h[0]!=0x67d558 || !read(node+8,&mesh,4) || !mesh || mesh>UINT32_MAX-11 ||
                    !read(mesh+8,&flags,4) || !read(node+12,box,24) ||
                    !surface.projectDepth(box,box+3,flags>>31,pose) ||
                    !append(flags&255,{mesh,0,surface.depthKey,0})) return false;
                break;
            }
            case 6: { // 5A53E0, current model of a track instance
                uint32_t table,index,model,transform,flags,range[2];
                if (!read(node+28,&table,4) || !table || table>UINT32_MAX-43 ||
                    !read(table+40,&index,4) || index>(UINT32_MAX-11-table)/8 ||
                    !read(table+8+index*8,&model,4)) return false;
                if (!model) break;
                if (model>UINT32_MAX-55 || !read(model+48,range,8) ||
                    range[1]<range[0] || (range[1]-range[0])%4 || (!range[0] && range[1]) ||
                    (range[1]-range[0])/4>8192 ||
                    !read(node+20,&transform,4) || !read(node+12,&flags,4)) return false;
                for (auto p=range[0];p<range[1];p+=4) {
                    uint32_t mesh,mode;
                    if (!read(p,&mesh,4) || !mesh || mesh>UINT32_MAX-11 || !read(mesh+8,&mode,4) ||
                        !append(mode&255,{mesh,transform,0,flags})) return false;
                }
                break;
            }
            case 12: { // 553AD0, distant foliage only
                uint32_t category,mesh,key;
                float center[3],limit;
                if (!read(node+8,&category,4) || category>=2 ||
                    !read(0x67b198+4*category,&limit,4) || !read(node+64,center,12) ||
                    !read(node+12,&mesh,4)) return false;
                double depth=0;
                for (int j=2;j>=0;--j) depth+=(double(center[j])-pose[12+j])*pose[8+j];
                depth*=scale;
                if (!std::isfinite(depth) || !std::isfinite(limit)) return false;
                if (mesh && depth<=limit) {
                    float value=float(depth);
                    std::memcpy(&key,&value,4);
                    if (!append(15+category,{mesh,0,key,0xff000000})) return false;
                }
                break;
            }
            default: break; // The auxiliary camera ignores all other kinds.
            }
        }
        return true;
    }
};
}
