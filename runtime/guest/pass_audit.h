#pragma once
#include "../compat/group_packet.h"
#include "../scene/post_gate.h"
#include <cstdio>

namespace fo2guest {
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
