#pragma once
#include "drawable.h"
#ifdef FO2_BAKED_REPLAY
#include "baked_replay.h"
#endif
#include "raster_probe.h"
#include "backend_probe.h"
#include "cpu_race.h"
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
    const bool isolate=std::getenv("FO2_ISOLATE_RENDER")!=nullptr;
    const bool shaderAB=std::getenv("FO2_SHADER_AB")!=nullptr;
    const bool streamAB=shaderAB || std::getenv("FO2_STREAM_AB")!=nullptr;
    const bool backendAB=std::getenv("FO2_BACKEND_AB")!=nullptr;
    const bool rasterAB=std::getenv("FO2_RASTER_AB")!=nullptr;
    const bool drawAB=std::getenv("FO2_DRAW_AB")!=nullptr;
    std::vector<unsigned long> pixelCRC,skipCRC;
    unsigned referenceDraws=0;
    bool frozen=false;
    const bool compare=std::getenv("FO2_GLES_CACHE_AB")!=nullptr;
    bool started=false, scene=false, enabled=std::getenv("FO2_GLES_REPLAY")!=nullptr;
    fo2scene::Visibility view;
    fo2scene::PreparedGeometry prepared;

    bool reserve(size_t n) {
        const size_t limit=(backendAB ? 6u : rasterAB ? 8u : 24u)<<20;
        if (n>limit-bytes) {
            std::fprintf(stderr,"[REPLAY] budget reached bytes=%zu next=%zu commands=%zu\n",
                         bytes,n,current.commands.size());
            recording=false;
            return false;
        }
        bytes+=n;
        return true;
    }
    static bool checksum(Drawable& d,unsigned long& value,const char* snapshot=nullptr) {
        Bytes pixels;
        if (!d.readFrame(pixels) || pixels.empty()) {
            std::fprintf(stderr,"[REPLAY] readback failed\n");
            return false;
        }
        // The iOS host sets the working directory to the unique session log
        // directory. Capture only warm-up frames, outside timed loops.
        if (snapshot) {
            FILE* out=std::fopen(snapshot,"wb");
            if (!out) return false;
            const size_t written=std::fwrite(pixels.data(),1,pixels.size(),out);
            if (std::fclose(out)!=0 || written!=pixels.size()) return false;
        }
        value=crc32(0,pixels.data(),pixels.size());
        return true;
    }
#ifdef FO2_BAKED_REPLAY
#ifdef FO2_REPLAY_LIMITS
#include "baked_limits.inc"
#endif
    bool ceiling(Drawable& d,ActivityGate& gate) {
        using B=BackendProbe;
        if (frames.size()!=2) return false;
        frozen=true;
        size_t capacity[2]={};
        RasterProbe probe(false,true);
        // Measure the live stream path first and last. Within each resident
        // block keep identical buffers alive across both submission paths.
        for (unsigned block=0;block<4;++block) {
            const bool resident=block==1 || block==2;
            B test(resident ? B::Resident : B::Fast);
            struct Release {
                Drawable& d;
                ActivityGate& gate;
                ~Release() { auto lease=gate.enter(); d.finishReplay(true); }
            } release{d,gate};
            for (int j=0;j<2;++j) test.stream[j].capacity=capacity[j];
            std::vector<BakedFrame> tape(frames.size());
            auto cycle=[&](bool baked,bool record,bool check,bool warm) {
                test.begin(warm);
                probe.draws=0;
                for (size_t i=0;i<frames.size();++i) {
                    auto lease=gate.enter();
                    auto& t=tape[i];
                    if (baked) {
                        if (!submitBaked(d,t)) return false;
                        probe.draws+=t.draws;
                    } else {
                        if (record) BakedFrame::recording=&t;
                        for (auto& command:frames[i].commands) if (!command(d)) {
                            BakedFrame::recording=nullptr;
                            return false;
                        }
                        BakedFrame::recording=nullptr;
                        if (record) {
                            std::fprintf(stderr,"[BAKE] frame=%zu calls=%zu draws=%u valid=%d\n",i,t.calls.size(),t.draws,t.valid);
                            if (!t.valid || !t.draws) return false;
                        }
                    }
                    if (check) {
                        unsigned long crc=0;
                        if (!checksum(d,crc) || crc!=frames[i].crc) {
                            std::fprintf(stderr,"[BAKE] mismatch frame=%zu baked=%d got=%lx expected=%lx\n",i,baked,crc,frames[i].crc);
                            return false;
                        }
                    }
                    if (!d.present()) return false;
                }
                if (!referenceDraws) referenceDraws=probe.draws;
                if (!referenceDraws || referenceDraws!=probe.draws || test.shows!=frames.size()) return false;
                if (!baked) for (int j=0;j<2;++j) {
                    auto& st=test.stream[j];
                    if (!capacity[j]) capacity[j]=st.used;
                    if (st.used!=capacity[j] || (resident && st.cursor!=st.sizes.size())) return false;
                }
                return warm || !test.uploads;
            };
            if (!cycle(false,false,true,true) || capacity[0]+capacity[1]>(8u<<20)) return false;
#ifdef FO2_REPLAY_LIMITS
            if (!resident) continue;
            return limits(d,gate,test,probe);
#endif
            if (resident && !cycle(false,true,true,false)) return false;
            for (unsigned arm=0;arm<(resident?2u:1u);++arm) {
                const bool baked=resident && (block==1 ? arm==1 : arm==0);
                const char* mode=baked?"baked":resident?"resident":"fast";
                if (!cycle(baked,false,true,false)) return false;
                { auto lease=gate.enter(); d.finishReplay(false); }
                for (unsigned loop=1;loop<=6;++loop) {
                    const double cpu=raceCpuMs(false);
                    const auto start=Clock::now();
                    for (int rep=0;rep<4;++rep) if (!cycle(baked,false,false,false)) return false;
                    { auto lease=gate.enter(); d.finishReplay(false); }
                    double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
                    double end=raceCpuMs(false);
                    std::fprintf(stderr,"[BAKE] mode=%s loop=%u frames=8 ms=%.3f renderCPU=%.3f draws=%u shows=%u\n",
                        mode,loop,ms,cpu<0 || end<cpu ? -1:(end-cpu)/8,probe.draws*4,test.shows*4);
                }
                if (!cycle(baked,false,true,false)) return false;
            }
        }
        return true;
    }
#endif
    bool backend(Drawable& d,ActivityGate& gate) {
#ifdef FO2_BAKED_REPLAY
        if (streamAB) return ceiling(d,gate);
#endif
        using B=BackendProbe;
        frozen=true;
        size_t capacity[2]={};
        std::vector<unsigned long> flat;
        constexpr const char* names[]={"full","resident","simple","offscreen","client","stock","fast"};
        constexpr B::Mode backendModes[]={B::Full,B::Resident,B::Simple,B::Offscreen,
                                          B::Offscreen,B::Simple,B::Resident,B::Full};
        constexpr B::Mode streamModes[]={B::Full,B::Client,B::Client,B::Full,
                                         B::Client,B::Full,B::Full,B::Client};
        constexpr B::Mode shaderModes[]={B::Stock,B::Fast,B::Fast,B::Stock,
                                         B::Fast,B::Stock,B::Stock,B::Fast};
        unsigned series=0;
        for (auto mode:(shaderAB ? shaderModes : streamAB ? streamModes : backendModes)) {
            ++series;
            B test(mode);
            RasterProbe probe(false,true);
            for (int i=0;i<2;++i) test.stream[i].capacity=capacity[i];
            struct Release {
                Drawable& d;
                ActivityGate& gate;
                ~Release() { auto lease=gate.enter(); d.finishReplay(true); }
            } release{d,gate};
            const bool separate=mode==B::Simple || mode==B::Stock;
            const bool recordFlat=separate && flat.empty();
            for (unsigned loop=0;loop<=12;++loop) {
                test.begin(loop==0);
                probe.draws=0;
                const double game=raceCpuMs(true),render=raceCpuMs(false);
                const auto start=Clock::now();
                for (size_t i=0;i<frames.size();++i) {
                    auto lease=gate.enter();
                    const auto& f=frames[i];
                    for (auto& command:f.commands) if (!command(d)) {
                        std::fprintf(stderr,"[BACKEND] rejected mode=%s loop=%u frame=%zu\n",names[mode],loop,i);
                        return false;
                    }
                    if (!loop) {
                        unsigned long crc=0;
                        char path[40]{};
                        if (shaderAB && series<=2)
                            std::snprintf(path,sizeof path,"shader-%s-%zu.rgba",names[mode],i);
                        if (!checksum(d,crc,*path ? path : nullptr)) return false;
                        if (recordFlat) flat.push_back(crc);
                        if (crc!=(separate ? flat[i] : f.crc)) {
                            std::fprintf(stderr,"[BACKEND] CRC mismatch mode=%s frame=%zu\n",names[mode],i);
                            return false;
                        }
                    }
                    if (!d.present()) return false;
                }
                // Drain once per clip, including the no-Present arm. Do not
                // confuse buffered CPU submission with completed GPU work.
                { auto lease=gate.enter(); d.finishReplay(false); }
                double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
                const double g=raceCpuMs(true),r=raceCpuMs(false);
                if (!referenceDraws) referenceDraws=probe.draws;
                if (!referenceDraws || referenceDraws!=probe.draws ||
                    test.shows!=(mode==B::Offscreen ? 0u : frames.size())) return false;
                for (int j=0;j<2;++j) {
                    const auto& stream=test.stream[j];
                    if (!capacity[j]) capacity[j]=stream.used;
                    if (stream.used!=capacity[j] || (mode==B::Resident && stream.cursor!=stream.sizes.size()))
                        return false;
                }
                if (!loop) {
                    if (capacity[0]+capacity[1]>(8u<<20)) return false;
                    if (mode==B::Simple) {
                        bool changed=false;
                        for (size_t i=0;i<frames.size();++i) changed|=flat[i]!=frames[i].crc;
                        if (!changed) return false;
                    }
                    if (mode==B::Stock && recordFlat) {
                        unsigned changed=0;
                        for (size_t i=0;i<frames.size();++i) changed+=flat[i]!=frames[i].crc;
                        std::fprintf(stderr,"[SHADER] changed=%u frames=%zu\n",changed,frames.size());
                    }
                    std::fprintf(stderr,"[BACKEND] check=%s mode=%s frames=%zu streamBytes=%zu\n",
                        recordFlat?"record":"verified",names[mode],frames.size(),capacity[0]+capacity[1]);
                    continue;
                }
                if (mode==B::Resident && test.uploads) return false;
                std::fprintf(stderr,"[BACKEND] mode=%s loop=%u frames=%zu ms=%.3f gameCPU=%.3f renderCPU=%.3f draws=%u uploads=%u bytes=%zu shows=%u\n",
                    names[mode],loop,frames.size(),ms,game<0 || g<game ? -1:(g-game)/frames.size(),
                    render<0 || r<render ? -1:(r-render)/frames.size(),probe.draws,test.uploads,test.bytes,test.shows);
            }
        }
        return true;
    }
    void run(Drawable& d, ActivityGate& gate) {
        if (backendAB) {
            const bool ok=backend(d,gate);
            std::fprintf(stderr,"[BACKEND] end=%s\n",ok?"complete":"failed");
            std::fflush(stderr);
            return;
        }
        if (isolate) {
            // Mirrored order, one untimed checksum pass per arm.
            static constexpr unsigned two[]={0,1,1,0},three[]={0,1,2,2,1,0};
            for (unsigned i=0;i<(drawAB?6u:4u);++i) {
                unsigned mode=drawAB ? three[i] : two[i];
                frozen=rasterAB || mode!=0;
                RasterProbe probe(mode!=0,rasterAB,mode==2);
                if (!measure(d,gate,rasterAB?9:3)) {
                    std::fprintf(stderr,"[ISOLATE] end=failed\n");
                    return;
                }
            }
            std::fprintf(stderr,"[ISOLATE] end=complete\n");
            std::fflush(stderr);
            return;
        }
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
            auto* probe=RasterProbe::active;
            if (probe) probe->draws=0;
            const bool pixel=probe && probe->pixel;
            const bool skip=probe && probe->skip;
            auto& reference=skip ? skipCRC : pixelCRC;
            const bool recordPixel=pixel && reference.empty();
            double total=0;
            const double game=isolate ? raceCpuMs(true) : -1;
            const double render=isolate ? raceCpuMs(false) : -1;
            for (const auto& frame:frames) {
                auto lease=gate.enter();
                const auto start=Clock::now();
                for (auto& command:frame.commands) if (!command(d)) {
                    std::fprintf(stderr,"[REPLAY] rejected command\n");
                    return false;
                }
                unsigned long crc=0;
                bool valid=loop || checksum(d,crc);
                if (!loop && valid && recordPixel) reference.push_back(crc);
                const auto expected=(!loop && pixel && valid) ? reference.at(times.size()) : frame.crc;
                if (!loop) valid=valid && crc==expected;
                bool shown=d.present();
                if (!valid || !shown) {
                    std::fprintf(stderr,"[REPLAY] invalid frame=%zu expected=%08lx actual=%08lx shown=%d\n",
                                 times.size(),expected,crc,int(shown));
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
            if (probe) {
                if (!referenceDraws) referenceDraws=probe->draws;
                if (!referenceDraws || referenceDraws!=probe->draws) return false;
                if (!loop && pixel) {
                    bool changed=false;
                    for (size_t i=0;i<frames.size();++i) changed|=reference[i]!=frames[i].crc;
                    if (!changed) return false;
                    std::fprintf(stderr,"[RASTER] pixelCRC=%s frames=%zu first=%08lx mode=%s\n",
                                 recordPixel?"record":"verified",frames.size(),reference.front(),skip?"skip":"pixel");
                    continue;
                }
            }
            if (!loop) {
                std::fprintf(stderr,"[REPLAY] verified=%zu\n",frames.size());
                continue;
            }
            if (isolate) {
                const double g=raceCpuMs(true),r=raceCpuMs(false);
                std::fprintf(stderr,"[ISOLATE] mode=%s loop=%u frames=%zu ms=%.3f gameCPU=%.3f renderCPU=%.3f draws=%u issued=%u\n",
                             probe ? (skip?"skip":pixel?"pixel":"full") : (frozen?"frozen":"prepare"),loop,frames.size(),total,
                             game<0 || g<game ? -1 : (g-game)/frames.size(),
                             render<0 || r<render ? -1 : (r-render)/frames.size(),probe?probe->draws:0,probe && !skip?probe->draws:0);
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
        const bool cull=m.prepared && !std::getenv("FO2_CULL_BASELINE");
        fo2scene::PreparedGeometry mask;
        if (isolate && cull) {
            if (!reserve(m.prepared->hidden.size())) return;
            mask=*m.prepared;
        }
        current.commands.emplace_back([this,offscreen,submission=s,pass=m.pass,cull,mask=std::move(mask)](Drawable& d){
            if (cull && frozen) return d.drawMeshes(offscreen,{&submission,&mask,pass});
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
            const bool trigger=compare ? (visible>=12 && pressure>=2) : (visible>=80 && (ms>=85 || visible>=120));
#ifdef FO2_EFFECT_SPLIT
            const auto particles=BackendProbe::particles;
            BackendProbe::particles=0;
            const bool capture=streamAB ? ((visible>=120 && particles) || visible>=245) : visible==140;
#else
            const bool capture=visible==(streamAB ? 60u : 140u);
#endif
            if (isolate ? capture : trigger) {
                std::fprintf(stderr,"[REPLAY] trigger race=%u previous=%.2f ms evictions=%u\n",visible,ms,evictions);
                started=recording=true;
            }
            scene=false;
            return;
        }
        if (recording && !current.commands.empty() && checksum(d,current.crc)) {
            frames.push_back(std::move(current));
            current={};
            if (frames.size()<(streamAB ? 2u : backendAB ? 4u : rasterAB ? 6u : 48u)) return;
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
