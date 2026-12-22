#pragma once
#include "drawable.h"
#include "../render/activity_gate.h"
#include "../scene/prepared_geometry.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <unordered_set>
#include <zlib.h>

namespace fo2render::gles2 {
// One-shot diagnostic on the ordered consumer. Only immutable mesh snapshots
// are retained. The guest cannot advance its upload FIFO during playback.
class RenderReplay {
    using Clock = std::chrono::steady_clock;
    struct Frame {
        std::vector<std::function<bool(Drawable&)>> commands;
        unsigned long crc=0;
    };
    Frame current;
    std::vector<Frame> frames;
    std::unordered_set<const fo2scene::Resource*> dynamic;
    size_t bytes=0;
    Clock::time_point previous{};
    unsigned visible=0,pressure=0;
    const bool compare=std::getenv("FO2_GLES_CACHE_AB")!=nullptr;
    bool started=false, scene=false, enabled=std::getenv("FO2_GLES_REPLAY")!=nullptr;
    fo2scene::Visibility view;
    fo2scene::PreparedGeometry prepared;

    bool reserve(size_t n) {
        if (n>24*1024*1024-bytes) {
            std::fprintf(stderr,"[REPLAY] budget reached bytes=%zu next=%zu commands=%zu\n",
                         bytes,n,current.commands.size());
            recording=false;
            return false;
        }
        bytes+=n;
        return true;
    }
    static bool checksum(Drawable& d,unsigned long& value) {
        Bytes pixels;
        if (!d.readFrame(pixels) || pixels.empty()) {
            std::fprintf(stderr,"[REPLAY] readback failed\n");
            return false;
        }
        value=crc32(0,pixels.data(),pixels.size());
        return true;
    }
    void run(Drawable& d, ActivityGate& gate) {
        if (!compare) {
            measure(d,gate,5);
            return;
        }
        // ABBA balances drift. Each arm starts empty and warms up with CRC checks.
        for (unsigned mib:{12u,16u,16u,12u}) {
            {
                auto lease=gate.enter();
                d.resetGeometryCache(mib);
            }
            std::fprintf(stderr,"[REPLAY] cacheMiB=%u\n",mib);
            if (!measure(d,gate,2)) break;
        }
        auto lease=gate.enter();
        d.resetGeometryCache(16);
        std::fprintf(stderr,"[REPLAY] cache test ended\n");
    }
    bool measure(Drawable& d,ActivityGate& gate,unsigned loops) {
        std::fprintf(stderr,"[REPLAY] frames=%zu copied+dynamic=%zu first=%08lx\n",
                     frames.size(),bytes,frames.front().crc);
        for (unsigned loop=0;loop<=loops;++loop) {
            std::vector<double> times;
            times.reserve(frames.size());
            CacheSample sum;
            double total=0;
            for (const auto& frame:frames) {
                auto lease=gate.enter();
                const auto start=Clock::now();
                for (auto& command:frame.commands) if (!command(d)) {
                    std::fprintf(stderr,"[REPLAY] rejected command\n");
                    return false;
                }
                unsigned long crc=0;
                bool valid=loop || (checksum(d,crc) && crc==frame.crc);
                bool shown=d.present();
                if (!valid || !shown) {
                    std::fprintf(stderr,"[REPLAY] invalid frame=%zu expected=%08lx actual=%08lx shown=%d\n",
                                 times.size(),frame.crc,crc,int(shown));
                    return false;
                }
                double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
                const auto sample=d.cacheSample();
                sum.uploads+=sample.uploads;
                sum.evictions+=sample.evictions;
                sum.bytes+=sample.bytes;
                sum.resident=std::max(sum.resident,sample.resident);
                times.push_back(ms);
                total+=ms;
            }
            if (!loop) {
                std::fprintf(stderr,"[REPLAY] verified=%zu\n",frames.size());
                continue;
            }
            std::sort(times.begin(),times.end());
            std::fprintf(stderr,"[REPLAY] loop=%u fps=%.2f median=%.2f p95=%.2f ms uploads=%u evictions=%u KiB=%zu peakKiB=%zu\n",loop,
                         times.size()*1000/total,times[(times.size()-1)/2],times[(95*times.size()-1)/100],
                         sum.uploads,sum.evictions,sum.bytes>>10,sum.resident>>10);
        }
        return true;
    }
public:
    bool recording=false;
    void clear(std::shared_ptr<Image> target,ClearRegion region,Viewport viewport,const Scissor* rects) {
        if (!reserve(128+region.count*sizeof(Scissor))) { recording=false; return; }
        std::vector<Scissor> areas;
        if (!region.flags) return;
        if (region.count) areas.assign(rects,rects+region.count);
        current.commands.emplace_back([=](Drawable& d){
            return d.clearFrame(target,region,viewport,areas.empty()?nullptr:areas.data());
        });
    }
    void mesh(bool offscreen,const MeshPacket& m) {
        if (!enabled) return;
        scene|=m.submission->raceVisible.value_or(false);
        if (!recording) return;
        const auto& s=*m.submission;
        if (!reserve(sizeof(s)+128+s.items.size()*sizeof(fo2scene::Item))) {
            recording=false;
            return;
        }
        for (auto& item:s.items) {
            if (!reserve(item.mesh.updatedVertices.size()+item.mesh.updatedIndices.size())) return;
            for (auto& ptr:{item.vertex,item.index})
                if (ptr && ptr->dynamic && dynamic.insert(ptr.get()).second && !reserve(ptr->bytes.size())) return;
        }
        current.commands.emplace_back([this,offscreen,submission=s,pass=m.pass,cull=bool(m.prepared) && !std::getenv("FO2_CULL_BASELINE")](Drawable& d){
            if (cull) prepared.prepare(submission,view,true);
            return d.drawMeshes(offscreen,{&submission,cull?&prepared:nullptr,pass});
        });
    }
    void frontend(bool offscreen,const Draw& source,fo2scene::FrontendPass pass,const float* clip) {
        if (!reserve(sizeof(Draw)+128+source.vsConstants.size()+source.psConstants.size()+
                                  source.attributes.size()*sizeof(Attribute))) { recording=false; return; }
        Draw draw=source;
        // Frontend streams are mutable and often span a whole dynamic arena.
        // Freeze just the validated window read by Frontend::draw.
        size_t first=draw.vertexStart,count=draw.count;
        auto slice=[&](auto& buf,size_t start,size_t n) {
            if (!reserve(n)) return false;
            auto copy=std::make_shared<Buffer>();
            copy->bytes.assign(buf->bytes.begin()+start,buf->bytes.begin()+start+n);
            buf=std::move(copy);
            return true;
        };
        if (draw.indices) {
            if (!slice(draw.indices,draw.indexStart*draw.indexSize,count*draw.indexSize)) return;
            draw.indexStart=0;
            uint32_t low=UINT32_MAX,high=0;
            for (size_t i=0;i<count;++i) {
                uint32_t v=0;
                std::memcpy(&v,draw.indices->bytes.data()+i*draw.indexSize,draw.indexSize);
                low=std::min(low,v);
                high=std::max(high,v);
            }
            first=int64_t(low)+draw.baseVertex;
            count=high-low+1;
            draw.baseVertex=-int64_t(low);
        }
        if (!slice(draw.streams[0],draw.offsets[0]+first*draw.strides[0],count*draw.strides[0])) return;
        draw.offsets[0]=draw.vertexStart=0;
        std::array<float,16> matrix;
        std::copy_n(clip,16,matrix.begin());
        current.commands.emplace_back([draw=std::move(draw),offscreen,pass,matrix](Drawable& d){
            return d.drawFrontend(offscreen,draw,pass,matrix.data());
        });
    }
    void present(Drawable& d) {
        if (!enabled) return;
        if (!started) {
            const auto now=Clock::now();
            const auto ms=std::chrono::duration<double,std::milli>(now-previous).count();
            previous=now;
            if (!scene) return;
            ++visible;
            if (compare && visible==1) d.resetGeometryCache(12);
            const auto evictions=compare ? d.cacheSample().evictions : 0;
            pressure=evictions>=30 ? pressure+1 : 0;
            if (compare ? (visible>=12 && pressure>=2) : (visible>=80 && (ms>=85 || visible>=120))) {
                std::fprintf(stderr,"[REPLAY] trigger race=%u previous=%.2f ms evictions=%u\n",visible,ms,evictions);
                started=recording=true;
            }
            scene=false;
            return;
        }
        if (recording && !current.commands.empty() && checksum(d,current.crc)) {
            frames.push_back(std::move(current));
            current={};
            if (frames.size()<48) return;
        }
        recording=enabled=false;
        current={};
        if (frames.empty()) {
            if (compare) d.resetGeometryCache(16);
            std::fprintf(stderr,"[REPLAY] no complete frames\n");
        }
        else pending=true;
    }
    bool pending=false;
    void play(Drawable& d,ActivityGate& gate) {
        pending=false;
        run(d,gate);
        frames.clear();
        dynamic.clear();
    }
};
}
