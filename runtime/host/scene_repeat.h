#pragma once
#ifdef FO2_GLES2
#include "frame_pipeline.h"
#include <memory>
#include <unordered_map>

namespace fo2host::repeat {
using pipeline::Tick;
using pipeline::now;
inline bool enabled() {
    static const bool on=pipeline::enabled() && std::getenv("FO2_SCENE_REPEAT");
    return on;
}
// Never retain a strong owner: it would change the registry's copy-on-write behavior.
struct Stamp {
    std::weak_ptr<const void> vb,ib;
    uint64_t vr,ir;
    std::array<uint32_t,12> layout;
    bool operator==(const Stamp& b) const {
        return vr==b.vr && ir==b.ir && layout==b.layout &&
            !vb.owner_before(b.vb) && !b.vb.owner_before(vb) &&
            !ib.owner_before(b.ib) && !b.ib.owner_before(ib);
    }
};
struct Counts {
    unsigned hits=0,hidden=0,reads=0,terrain=0,eligible=0,same=0,landSame=0,duplicate=0;
    unsigned builds=0,packets=0,items=0,groups=0,overflow=0;
    Tick material=0,track=0,landTime=0;
};
struct Game : Counts {
    std::unordered_map<uint32_t,Stamp> last,current;
    void invalidate() { last.clear(); current.clear(); }
    template<class Item>
    void rebuilt(uint32_t object,uint32_t material,bool land,bool candidate,const Item& item) {
        ++reads;
        terrain+=land;
        const auto& m=item.mesh;
        if (!candidate || !m.vb || !m.ib || !item.vertex || !item.index ||
            item.vertex->dynamic || item.index->dynamic) return;
        ++eligible;
        Stamp stamp{item.vertex,item.index,item.vertex->revision,item.index->revision,
            {material,m.vb,m.ib,m.vertices,m.triangles,m.stride,m.base,m.minimum,m.start,
             unsigned(m.strip),m.uvOffset,unsigned(land)}};
        auto old=last.find(object);
        if (old!=last.end() && old->second==stamp) {
            ++same;
            landSame+=land;
        }
        // Keep the latest submission as the next frame's reference.
        if (current.size()>=4096 && !current.count(object)) { ++overflow; return; }
        duplicate+=!current.insert_or_assign(object,std::move(stamp)).second;
    }
    void end(uint64_t frame) {
        std::fprintf(stderr,"[REPEAT G] id=%llu hits=%u hidden=%u reads=%u terrain=%u eligible=%u same=%u landSame=%u duplicate=%u builds=%u packets=%u items=%u groups=%u overflow=%u material=%lld track=%lld landTime=%lld\n",
            (unsigned long long)frame,hits,hidden,reads,terrain,eligible,same,landSame,duplicate,
            builds,packets,items,groups,overflow,material/1000,track/1000,landTime/1000);
        last.swap(current);
        current.clear();
        static_cast<Counts&>(*this)={};
    }
};
struct Render {
    unsigned contexts=0,switches=0,batches=0,direct=0,stream=0;
    Tick context=0;
    void end(uint64_t frame) {
        std::fprintf(stderr,"[REPEAT R] id=%llu contexts=%u switches=%u batches=%u direct=%u stream=%u context=%lld\n",
            (unsigned long long)frame,contexts,switches,batches,direct,stream,context/1000);
        *this={};
    }
};
inline Game& game() { static thread_local Game g; return g; }
inline Render& render() { static thread_local Render r; return r; }
struct Timer {
    Tick* value;
    Tick start;
    explicit Timer(Tick* v):value(v),start(v ? now() : 0) {}
    ~Timer() { if (value) *value+=now()-start; }
};
}
#endif
