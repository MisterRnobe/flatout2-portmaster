#pragma once
#include "../compat/group_packet.h"
#include "../scene/post_gate.h"
#include <algorithm>
#include <cstdio>

namespace fo2guest {
// Producer only. Published packet payload is throughput, not resident memory.
// The byte arenas can roll over during loading before the next Present.
struct FrameMemory {
    size_t packetBytes=0,objects=0,packets=0;
    size_t peak=0,pairPeak=0,rollovers=0;
    void sample(size_t active,size_t previous) {
        peak=std::max(peak,active);
        pairPeak=std::max(pairPeak,active+previous);
    }
    void add(const fo2render::GroupPacket& g) {
        auto bytes=[](const auto& v) { return v.size()*sizeof(v.front()); };
        packetBytes+=sizeof(g)+bytes(g.materials)+bytes(g.objects)+bytes(g.slices)+bytes(g.uploads)
                     +bytes(g.poses)+bytes(g.raster)+bytes(g.samplers)+bytes(g.gaps);
        for (const auto& pose:g.poses) packetBytes+=bytes(pose.bones);
        objects+=g.objects.size();
        ++packets;
    }
    void report(unsigned long long frame,size_t reserved,size_t meshes,size_t passes) {
        using namespace fo2render;
        if (frame==1)
            std::fprintf(stderr,"[FO2 PASS SIZES] raster=%zu ordered=%zu defaults=%zu object=%zu native=%zu resolved=%zu group=%zu material=%zu sampling=%zu\n",
                         sizeof(RasterPass),sizeof(OrderedRasterPass),sizeof(MaterialDefaults),
                         sizeof(SceneObject),sizeof(MaterialObject<BackendHandles>),sizeof(ResolvedObject),
                         sizeof(GroupPacket),sizeof(ObjectMaterial),sizeof(MaterialSampling));
        std::fprintf(stderr,"[FO2 FRAME MEMORY] frame=%llu arena=%zu pair=%zu reserved=%zu rollovers=%zu packets=%zu objects=%zu payload=%zu meshes=%zu passes=%zu\n",
                     frame,peak,pairPeak,reserved,rollovers,packets,objects,packetBytes,meshes,passes);
        *this={};
    }
};

// Producer-side counts of omitted inputs, even when the pass default is null.
// Count actual draws only. State-only snapshots still publish compatibility keys.
struct PassInputs {
    unsigned draws=0, textures=0, clears=0, programs=0, layout=0, geometry=0;
    unsigned shadow=0,modulate=0,drivers=0,masks=0,candidates=0,water=0;
    unsigned raster=0, sampling=0, noSlices=0, unbinds=0;

    void add(const fo2render::GroupPacket& packet) {
        for (const auto& item:packet.objects) {
            if (!item.range.triangles) continue;
            ++draws;
            water+=item.range.program==fo2scene::GroupProgram::Water;
            candidates+=fo2scene::spriteCandidate(item.range.program);
            if (item.range.program==fo2scene::GroupProgram::Driver) ++drivers;
            if (item.range.program==fo2scene::GroupProgram::DriverMask) ++masks;
            if (item.range.program==fo2scene::GroupProgram::ShadowProjection) ++shadow;
            if (item.range.program==fo2scene::GroupProgram::Modulate) ++modulate;
            const auto& m=packet.materials[item.material];
            const auto& p=m.pipeline;
            const auto* local=item.sampling;
            for (unsigned i=0;i<m.textures.size();++i) {
                if (local && i<local->textures.size() && local->textures[i])
                    clears+=!local->textures[i]->get();
                else if (m.textures[i]) clears+=!*m.textures[i];
                else ++textures;
            }
            auto binding=[&](const auto& slot) {
                if (slot && !*slot) ++unbinds;
                return !slot;
            };
            programs+=binding(m.vertex)+binding(m.pixel);
            layout+=binding(m.layout);
            geometry+=!item.geometry.vertices;
            if (item.geometry.vertices && !item.geometry.vertices->buffer) ++unbinds;
            if (item.range.indexed) geometry+=binding(item.geometry.indices);
            noSlices+=item.firstSlice==item.endSlice;
            const auto& q=local ? local->pipeline : p;
            auto missing=[](const auto& a,const auto& b){return !a && !b;};
            raster+=missing(p.source,q.source)+missing(p.destination,q.destination)+
                missing(p.blend,q.blend)+missing(p.depthWrite,q.depthWrite)+
                missing(p.depthCompare,q.depthCompare)+missing(p.cull,q.cull)+
                missing(p.alphaEnabled,q.alphaEnabled)+missing(p.alphaCompare,q.alphaCompare)+
                missing(p.alphaReference,q.alphaReference);
            for (unsigned i=0;i<p.sampling.size();++i) {
                const auto& a=p.sampling[i];
                const auto& b=q.sampling[i];
                for (unsigned j=0;j<3;++j) sampling+=missing(a.address[j],b.address[j]);
                sampling+=missing(a.minLinear,b.minLinear)+missing(a.magLinear,b.magLinear)+
                    missing(a.mipLinear,b.mipLinear)+missing(a.mipEnabled,b.mipEnabled)+
                    missing(a.srgb,b.srgb)+missing(a.bias,b.bias)+missing(a.minLod,b.minLod)+
                    missing(a.anisotropy,b.anisotropy);
            }
        }
    }
    void report(const char* route,unsigned long long frame) const {
        std::fprintf(stderr,"[FO2 PASS INPUTS] frame=%llu route=%s draws=%u textures=%u clears=%u programs=%u layout=%u geometry=%u raster=%u sampling=%u noSlices=%u unbinds=%u\n",
            frame,route,draws,textures,clears,programs,layout,geometry,raster,sampling,noSlices,unbinds);
    }
};

struct PassAudit {
    PassInputs groups,singles;
    unsigned reverse=0,forward=0,poses=0,bones=0;
    unsigned meshes=0,scheduled=0,claims=0,seeds=0,misses=0;
    void submitted(unsigned long long frame) {
        std::fprintf(stderr,"[FO2 PASS ENTRY] frame=%llu meshes=%u\n",frame,meshes);
        std::fprintf(stderr,"[FO2 PROJECTION ENTRY] frame=%llu shadow=%u modulate=%u\n",
                     frame,groups.shadow,groups.modulate);
        std::fprintf(stderr,"[FO2 TWO PASS ENTRY] frame=%llu reverse=%u forward=%u\n",frame,reverse,forward);
        std::fprintf(stderr,"[FO2 DRIVER ENTRY] frame=%llu drivers=%u masks=%u poses=%u bones=%u\n",
                     frame,groups.drivers+singles.drivers,groups.masks+singles.masks,poses,bones);
        std::fprintf(stderr,"[FO2 SPRITE ENTRY] frame=%llu candidates=%u\n",
                     frame,groups.candidates+singles.candidates);
        std::fprintf(stderr,"[FO2 WATER ENTRY] frame=%llu requested=%u\n",frame,groups.water+singles.water);
        poses=bones=0;
        reverse=forward=0;
        groups.report("group",frame);
        singles.report("single",frame);
        groups={};
        singles={};
        meshes=0;
    }
    // Inspect only the retired arena. The first lit, textured mesh and the
    // first actual seed need not coincide (e.g. an offscreen attachment).
    template<class Groups>
    void handoff(const fo2scene::PostGate& gate,const Groups& groups,unsigned long long frame) {
        if (groups.empty()) return;
        size_t candidate=0,seed=0;
        for (size_t i=0;i<groups.size();++i) {
            const auto& g=groups[i];
            if (!candidate && g.submission.images.base && g.submission.lighting.valid) candidate=i+1;
            if (g.firstSeed) { seed=i+1; break; }
        }
        const auto& g=groups[seed ? seed-1 : candidate ? candidate-1 : 0];
        const auto& target=g.pass->inputs.color;
        const auto& camera=g.submission.camera;
        std::fprintf(stderr,"[FO2 HDR FRAME] frame=%llu race=%u scheduled=%u bypassed=%u seeded=%u "
                     "candidate=%zu seed=%zu lit=%u target=%p size=%ux%u camera=%.3f,%.3f,%.3f\n",
                     frame,unsigned(gate.raceVisible),unsigned(gate.scheduled),unsigned(gate.bypassed),
                     unsigned(gate.seeded),candidate,seed,unsigned(g.submission.lighting.valid),
                     static_cast<void*>(target.get()),target ? target->width : 0,target ? target->height : 0,
                     double(camera[12]),double(camera[13]),double(camera[14]));
    }
    void complete(const fo2scene::PostGate& gate,unsigned long long frame) {
        scheduled+=gate.scheduled;
        claims+=gate.bypassed;
        seeds+=gate.seeded;
        misses+=gate.missed();
        if (gate.missed()) {
            std::fprintf(stderr,"[FO2 HDR MISS] frame=%llu scheduled=%u claimed=%u seeded=%u\n",
                         frame,unsigned(gate.scheduled),unsigned(gate.bypassed),unsigned(gate.seeded));
            std::fflush(stderr);
        }
        if (frame%120) return;
        std::fprintf(stderr,"[FO2 HDR WINDOW] frame=%llu scheduled=%u claims=%u seeds=%u misses=%u\n",
                     frame,scheduled,claims,seeds,misses);
        scheduled=claims=seeds=misses=0;
    }
};
}
