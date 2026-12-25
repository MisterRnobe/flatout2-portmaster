// Included in RenderReplay. The warm resident streams stay alive throughout.
bool limits(Drawable& d, ActivityGate& gate, BackendProbe& test, RasterProbe& probe) {
    using B=BackendProbe;
#ifdef FO2_MASK_SPLIT
    const char* names[]={"stock","maskhud","maskworld","both"};
    const B::Stage variants[]={B::StockGLES,B::MaskHUD,B::MaskWorld,B::MaskBoth};
    unsigned long refs[4][2]={};
    for (int v:{0,1,2,3,3,2,1,0}) {
        B::stage=variants[v];
        const bool small=false, thin=false, off=false, flat=false;
#elif defined(FO2_DISCARD_SPLIT)
    const char* names[]={"stock","hudtest","planttest","other","test"};
    const B::Stage variants[]={B::StockGLES,B::HUDDiscard,B::PlantDiscard,B::OtherDiscard,B::NoTest};
    unsigned long refs[5][2]={};
    for (int v:{0,1,2,3,4,4,3,2,1,0}) {
        B::stage=variants[v];
        const bool small=false, thin=false, off=false, flat=false;
#elif defined(FO2_EFFECT_SPLIT)
    const char* names[]={"stock","test","blend","plants","hud","particles"};
    const B::Stage variants[]={B::StockGLES,B::NoTest,B::NoBlend,B::NoPlants,B::NoHUD,B::NoParticles};
    unsigned long refs[6][2]={};
    for (int v:{0,1,2,3,4,5,5,4,3,2,1,0}) {
        B::stage=variants[v];
        const bool small=false, thin=false, off=false, flat=false;
#elif defined(FO2_SHADER_STAGES)
    const char* names[]={"stock","grey","single","alpha","light","detail"};
    unsigned long refs[6][2]={};
    for (auto v:{B::StockGLES,B::Grey,B::Single,B::Alpha,B::Light,B::Detail,
                 B::Detail,B::Light,B::Alpha,B::Single,B::Grey,B::StockGLES}) {
        B::stage=v;
        const bool small=false, thin=false, off=false, flat=v==B::Grey;
#else
    enum Variant { Base, Off, Half, Flat, Thin };
    const char* names[]={"base","off","half","flat","thin"};
    unsigned long refs[5][2]={};
    for (auto v:{Base,Off,Half,Flat,Thin,Thin,Flat,Half,Off,Base}) {
        const bool small=v==Half, thin=v==Thin, off=v==Off, flat=v==Flat;
#endif
        struct Reset {
            Drawable& d;
            ActivityGate& gate;
            bool small;
            ~Reset() {
#ifdef FO2_SHADER_STAGES
                B::stage=B::StockGLES;
#endif
                B::flatReplay=false;
                if (small) { auto lease=gate.enter(); halfTarget(d,false); }
            }
        } reset{d,gate,small};
        B::flatReplay=flat;
        BakedFrame tape[2];
        if (small) {
            auto lease=gate.enter();
            if (!halfTarget(d,true)) return false;
        }
        // Warm shader programs and state caches before recording. Keep
        // all stream offsets identical even when omitting draw calls.
        for (int pass=0;pass<2;++pass) {
            test.begin(false);
            probe.draws=0;
            for (unsigned i=0;i<2;++i) {
                auto lease=gate.enter();
                auto& t=tape[i];
                t.half=small;
                t.thin=thin;
#ifdef FO2_SHADER_STAGES
                B::directLight=B::fogged=B::detailDraws=0;
#endif
                if (pass) BakedFrame::recording=&t;
                // Missing sky and opaque draws can expose stale pixels.
                if (t.thin) clearThin(d);
                for (auto& command:frames[i].commands) if (!command(d)) {
                    BakedFrame::recording=nullptr;
                    return false;
                }
                BakedFrame::recording=nullptr;
                if (pass) {
                    unsigned long crc=0;
                    const char* snapshot=nullptr;
#ifdef FO2_SHADER_STAGES
                    char path[64];
                    std::snprintf(path,sizeof path,"stage-%s-%u.rgba",names[v],i);
                    if (!refs[v][i]) snapshot=path;
#ifdef FO2_MASK_SPLIT
                    std::fprintf(stderr,"[EFFECT] mode=%s i=%u maskhud=%u maskworld=%u both=%u masked=%u test=%u\n",
                        names[v],i,t.maskHUD,t.maskWorld,t.maskHUD+t.maskWorld,t.masked,t.tested);
#elif defined(FO2_DISCARD_SPLIT)
                    std::fprintf(stderr,"[EFFECT] mode=%s i=%u hudtest=%u planttest=%u other=%u test=%u\n",
                        names[v],i,t.hudTests,t.plantTests,t.otherTests,t.tested);
#elif defined(FO2_EFFECT_SPLIT)
                    std::fprintf(stderr,"[EFFECT] mode=%s i=%u test=%u blend=%u plants=%u hud=%u particles=%u\n",
                        names[v],i,t.tested,t.blended,t.plants,t.hud,t.particles);
#else
                    std::fprintf(stderr,"[STAGE] mode=%s i=%u directional=%u fog=%u terrain=%u\n",
                        names[v],i,B::directLight,B::fogged,B::detailDraws);
#endif
#endif
                    if (!t.valid || !t.draws || !checksum(d,crc,snapshot)) return false;
                    std::fprintf(stderr,"[LIMIT] check=%s frame=%u crc=%08lx draws=%u total=%u\n",
                        names[v],i,crc,t.draws,t.seen);
                    if (((int(v)==0 || off) && crc!=frames[i].crc) || (refs[v][i] && crc!=refs[v][i])) return false;
                    refs[v][i]=crc;
                }
                if (!d.present()) return false;
            }
            if (test.uploads || probe.draws!=referenceDraws) return false;
            for (auto& st:test.stream) if (st.cursor!=st.sizes.size()) return false;
        }
        if (tape[0].seen+tape[1].seen!=referenceDraws) return false;
        test.mode=off ? B::Offscreen : B::Resident;
        auto play=[&](bool check) {
            for (unsigned i=0;i<2;++i) {
                auto lease=gate.enter();
                if (!submitBaked(d,tape[i])) return false;
                if (check) {
                    unsigned long crc=0;
                    if (!checksum(d,crc) || crc!=refs[v][i]) {
                        std::fprintf(stderr,"[LIMIT] mismatch=%s i=%u got=%08lx expected=%08lx\n",
                            names[v],i,crc,refs[v][i]);
                        return false;
                    }
                }
                if (!d.present()) return false;
            }
            return true;
        };
        if (!play(true)) return false;
        { auto lease=gate.enter(); d.finishReplay(false); }
        for (unsigned loop=1;loop<=6;++loop) {
            test.shows=0;
            const double cpu=raceCpuMs(false);
            const auto start=Clock::now();
            for (int rep=0;rep<4;++rep) if (!play(false)) return false;
            { auto lease=gate.enter(); d.finishReplay(false); }
            double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            double end=raceCpuMs(false);
            if (test.shows!=(off ? 0u : 8u)) return false;
            std::fprintf(stderr,"[LIMIT] mode=%s loop=%u frames=8 ms=%.3f renderCPU=%.3f draws=%u shows=%u\n",
                names[v],loop,ms,cpu<0 || end<cpu ? -1:(end-cpu)/8,(tape[0].draws+tape[1].draws)*4,test.shows);
        }
        if (!play(true)) return false;
        test.mode=B::Resident;
    }
    return true;
}
