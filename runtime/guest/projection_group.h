#pragma once
#include "../scene/frame.h"
#include <cstdint>

namespace fo2guest {
// Own the pass and instance iteration of 557060. The material callbacks
// still bind the target, effect and mesh. Never replay a partially run pass.
template<class Read,class Write,class Invoke>
bool projectionGroup(const fo2scene::Frame& frame,uint32_t queues,Read read,Write write,Invoke invoke) {
    if (frame.batches.empty() || !queues || queues>UINT32_MAX-0x14f) return false;
    const auto batch=frame.batches.back();
    if (batch.bucket!=4 || !batch.count || batch.first>frame.instances.size() ||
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
    const auto passes=int32_t(invoke(renderer,begin,{batch.material}));
    for (int32_t p=0;p<passes;++p) {
        invoke(renderer,pass,{uint32_t(p)});
        for (uint32_t i=0;i<batch.count;++i) {
            const auto& item=frame.instances[batch.first+i];
            if (world!=item.transformKey) {
                world=item.transformKey;
                write(queues+0x14c,world);
                if (world) invoke(renderer,set,{world});
                else invoke(renderer,reset,{});
            }
            invoke(renderer,draw,{item.object,item.flags});
        }
    }
    invoke(renderer,end,{});
    return true;
}
}
