#pragma once
#include "../scene/frame.h"
#include "../scene/material_batch.h"
#include <cstdint>
#include <stdexcept>

namespace fo2guest {
template<class Read>
bool groupStart(const fo2scene::Frame& frame,uint32_t queues,bool twoPass,Read read,
                const uint32_t* cursor,uint32_t& world) {
    if (frame.batches.empty() || (!cursor && (!queues || queues>UINT32_MAX-0x14f))) return false;
    const auto batch=frame.batches.back();
    // Slot 0 is only routed here for a validated reflection-only window
    // from the native sorter. Never traverse it via the guest queue.
    const bool nativeWindow=batch.bucket==0 && cursor;
    if ((twoPass ? (batch.bucket!=6 && batch.bucket!=19) :
         (!nativeWindow && batch.bucket!=1 && batch.bucket!=2 && batch.bucket!=4 && batch.bucket!=5 &&
          batch.bucket!=7 && batch.bucket!=8 && batch.bucket!=17)) ||
        !batch.count || batch.first>frame.instances.size() ||
        batch.count>frame.instances.size()-batch.first) return false;
    world=cursor ? *cursor : 0;
    if (!cursor && batch.bucket!=17 && !read(queues+0x14c,&world,4)) return false;
    return true;
}

// One traversal for packed materials and reference callbacks. Never replay
// a partially submitted pass.
template<bool TwoPass,class Read,class Write,class Sink>
bool visitMaterialGroup(const fo2scene::Frame& frame,uint32_t queues,Read read,Write write,Sink& sink,uint32_t* cursor=nullptr) {
    uint32_t world;
    if (!groupStart(frame,queues,TwoPass,read,cursor,world)) return false;
    const auto batch=frame.batches.back();
    auto publish=[&] {
        if (cursor) *cursor=world;
        else write(queues+0x14c,world);
    };
    auto render=[&](bool reverse) {
        const auto passes=int32_t(sink.begin(batch.material));
        for (int32_t p=0;p<passes;++p) {
            sink.pass(uint32_t(p));
            for (uint32_t i=0;i<batch.count;++i) {
                const auto index=reverse ? batch.count-1-i : i;
                const auto& item=frame.instances[batch.first+index];
                if (batch.bucket!=17 && world!=item.transformKey) {
                    world=item.transformKey;
                    if (!reverse) publish();
                    sink.world(world);
                }
                sink.draw(index,item);
            }
            // 557434 publishes the reverse traversal's local key only at pass end.
            if (reverse) publish();
        }
        sink.end();
    };
    if constexpr (TwoPass) {
        const uint32_t m=batch.material;
        uint32_t blend,threshold,flags;
        if (!m || m>UINT32_MAX-0x6b ||
            !read(m+0x14,&blend,4) || !read(m+0x18,&threshold,4) ||
            !read(m+0x68,&flags,4)) return false;
        write(m+0x18,192);
        write(m+0x14,0);
        write(m+0x68,(flags & ~2u) | 0x40u);
        sink.traversal(fo2scene::MaterialTraversal::Reverse,batch.count);
        sink.depth(4);
        render(true);
        write(m+0x14,blend);
        // 55746B sets bit 1 on the current flags, preserving callback changes.
        if (!read(m+0x68,&flags,4)) throw std::runtime_error("Lost two-pass material");
        write(m+0x68,flags | 2u);
        write(m+0x18,threshold);
        sink.traversal(fo2scene::MaterialTraversal::Forward,batch.count);
        sink.depth(2);
    }
    render(false);
    return true;
}

// Keep renderer method resolution independent of the raster queue layout.
template<bool TwoPass,class Read,class Invoke,class Visit>
bool withMaterialCallbacks(Read read,Invoke invoke,Visit visit) {
    uint32_t renderer=0,table=0;
    if (!read(0x8da718,&renderer,4) || !renderer || !read(renderer,&table,4) ||
        !table || table>UINT32_MAX-0xcb) return false;
    struct Callbacks {
        Invoke& call;
        uint32_t renderer,open,close,select,reset,set,submit,mode;
        void traversal(fo2scene::MaterialTraversal,uint32_t) {}
        void depth(uint32_t value) { call(renderer,mode,{3,value}); }
        uint32_t begin(uint32_t material) { return call(renderer,open,{material}); }
        void pass(uint32_t index) { call(renderer,select,{index}); }
        void world(uint32_t key) {
            if (key) call(renderer,set,{key});
            else call(renderer,reset,{});
        }
        void draw(uint32_t,const fo2scene::Instance& item) { call(renderer,submit,{item.object,item.flags}); }
        void end() { call(renderer,close,{}); }
    } callbacks{invoke,renderer};
    auto method=[&](unsigned offset,uint32_t& fn) {
        return read(table+offset,&fn,4) && fn;
    };
    if (!method(0x74,callbacks.open) || !method(0x78,callbacks.close) || !method(0x7c,callbacks.select) ||
        !method(0xa4,callbacks.reset) || !method(0xa8,callbacks.set) || !method(0xc8,callbacks.submit) ||
        (TwoPass && !method(0x68,callbacks.mode))) return false;
    return visit(callbacks);
}
}
