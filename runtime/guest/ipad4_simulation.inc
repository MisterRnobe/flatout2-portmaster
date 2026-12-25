// FO2_SIMULATION_ONLY: use the game loop's update boundary as the clock.
// No guest Present, no synthetic frame submission and no rescaling of dt.
extern "C" int fo2SimulationOnly() {
    using namespace fo2host::pipeline;
    static thread_local bool done=false;
    static thread_local unsigned warm=0,blocks=0,loops=0,zero=0,lastSteps=0;
    static thread_local unsigned pilot=0,ai=0,observed=0,presents=0,shown=0;
    static thread_local Tick begin=0,cpu=0;
    static thread_local std::array<Tick,Count> spent{};
    if (done || !enabled() || simPilot<1200 || !fo2IosAutopilot()) return 0;
    if (!fo2InRace()) {
        if (warm) {
            std::fprintf(stderr,"[SIM ONLY] end=interrupted blocks=%u\n",blocks);
            done=true;
        }
        return 0;
    }
    auto& line=local();
    const Tick t=now();
    lastPresentMs=steadyMs(); // progress heartbeat while the display is frozen
    qpcStreak=0;
    if (++warm<20) return 1;
    if (begin) {
        ++loops;
        zero+=line.steps==lastSteps;
        lastSteps=line.steps;
        if (t-begin<1000000000LL) return 1;
    }
    line.change(line.current,t);
    const auto used=cpuUs();
    auto elapsed=[&](Phase p){return (line.spent[p]-spent[p])/1000;};
    const unsigned display=fo2render::presentedFrames();
    if (begin) {
        std::fprintf(stderr,"[SIM ONLY] block=%u loops=%u zero=%u steps=%u pilot=%u ai=%u wall=%lld cpu=%lld update=%lld physics=%lld collision=%lld frame=%lld world=%lld hud=%lld effects=%lld quads=%lld observe=%u present=%u shown=%u\n",
            ++blocks,loops,zero,line.steps,simPilot-pilot,simAI-ai,(t-begin)/1000,used-cpu,
            elapsed(Update),elapsed(Physics),elapsed(Collision),elapsed(Frame),elapsed(World),
            elapsed(Hud),elapsed(Effects),elapsed(Quads),simObserve-observed,simPresent-presents,display-shown);
        if (blocks==40) {
            std::fprintf(stderr,"[SIM ONLY] end=complete\n");
            done=true;
            return 0;
        }
    } else std::fprintf(stderr,"[SIM ONLY] begin pilot=%u ai=%u shown=%u\n",simPilot,simAI,display);
    begin=t; cpu=used; spent=line.spent;
    line.steps=lastSteps=loops=zero=0;
    pilot=simPilot; ai=simAI; observed=simObserve; presents=simPresent; shown=display;
    return 1;
}
