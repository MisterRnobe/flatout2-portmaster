#pragma once
#include "../scene/frame.h"
#include <cstdint>
#include <stdexcept>

namespace fo2guest {
// Own pass and instance iteration for 557060 and 557320. The material callbacks
// still bind the target, effect and mesh. Never replay a partially run pass.
template<bool TwoPass, class Read,class Write,class Invoke>
bool runMaterialGroup(const fo2scene::Frame& frame,uint32_t queues,Read read,Write write,Invoke invoke) {
    if (frame.batches.empty() || !queues || queues>UINT32_MAX-0x14f) return false;
    const auto batch=frame.batches.back();
    if ((TwoPass ? (batch.bucket!=6 && batch.bucket!=19) : batch.bucket!=4) ||
        !batch.count || batch.first>frame.instances.size() ||
        batch.count>frame.instances.size()-batch.first) return false;
    uint32_t renderer=0,table=0,world=0;
    if (!read(0x8da718,&renderer,4) || !renderer || !read(renderer,&table,4) ||
        !table || table>UINT32_MAX-0xcb || !read(queues+0x14c,&world,4)) return false;
    uint32_t begin,end,pass,reset,set,draw;
    auto method=[&](unsigned offset,uint32_t& fn) {
        return read(table+offset,&fn,4) && fn;
    };
    if (!method(0x74,begin) || !method(0x78,end) || !method(0x7c,pass) ||
        !method(0xa4,reset) || !method(0xa8,set) || !method(0xc8,draw)) return false;
    auto render=[&](bool reverse) {
        const auto passes=int32_t(invoke(renderer,begin,{batch.material}));
        for (int32_t p=0;p<passes;++p) {
            invoke(renderer,pass,{uint32_t(p)});
            for (uint32_t i=0;i<batch.count;++i) {
                const auto index=reverse ? batch.count-1-i : i;
                const auto& item=frame.instances[batch.first+index];
                if (world!=item.transformKey) {
                    world=item.transformKey;
                    if (!reverse) write(queues+0x14c,world);
                    if (world) invoke(renderer,set,{world});
                    else invoke(renderer,reset,{});
                }
                invoke(renderer,draw,{item.object,item.flags});
            }
            // 557434 publishes the reverse traversal's local key only at pass end.
            if (reverse) write(queues+0x14c,world);
        }
        invoke(renderer,end,{});
    };
    if constexpr (TwoPass) {
        const uint32_t m=batch.material;
        uint32_t mode,blend,threshold,flags;
        if (!m || m>UINT32_MAX-0x6b || !method(0x68,mode) ||
            !read(m+0x14,&blend,4) || !read(m+0x18,&threshold,4) ||
            !read(m+0x68,&flags,4)) return false;
        write(m+0x18,192);
        write(m+0x14,0);
        write(m+0x68,(flags & ~2u) | 0x40u);
        invoke(renderer,mode,{3,4});
        render(true);
        write(m+0x14,blend);
        // 55746B sets bit 1 on the current flags, preserving callback changes.
        if (!read(m+0x68,&flags,4)) throw std::runtime_error("Lost two-pass material");
        write(m+0x68,flags | 2u);
        write(m+0x18,threshold);
        invoke(renderer,mode,{3,2});
    }
    render(false);
    return true;
}
}
