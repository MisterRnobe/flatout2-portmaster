// One producer frame at a time. Replay permission queries only, never pointers
// into the scene or its bytes. The same end-of-frame mappings serve both paths.
struct SceneReadTrace {
    struct Query { uint32_t address; size_t bytes; };
    std::vector<Query> queries;
    unsigned total=0;
    void record(uint32_t address,size_t bytes) {
        ++total;
        if (queries.size()<131072) queries.push_back({address,bytes});
    }
    void measure(unsigned frame,const GuestMemory& mem) const {
        unsigned mismatches=0;
        for (auto q:queries)
            mismatches+=mem.readable(q.address,q.bytes)!=mem.sceneReadable(q.address,q.bytes);
        for (bool indexed:{false,true,true,false}) {
            unsigned allowed=0;
            auto begin=std::chrono::steady_clock::now();
            if (indexed) {
                for (auto q:queries) allowed+=mem.sceneReadable(q.address,q.bytes);
            } else {
                for (auto q:queries) allowed+=mem.readable(q.address,q.bytes);
            }
            double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
            std::fprintf(stderr,"[SCENE READ] race=%u total=%u sampled=%zu mismatch=%u indexed=%d allowed=%u ms=%.3f\n",
                         frame,total,queries.size(),mismatches,int(indexed),allowed,ms);
        }
    }
};
static std::atomic<bool> traceSceneReads{false};
static thread_local SceneReadTrace* sceneReadTrace=nullptr;
static void profileSceneReads() {
    static unsigned visible=0;
    static SceneReadTrace trace;
    if (sceneReadTrace) {
        traceSceneReads.store(false,std::memory_order_relaxed);
        sceneReadTrace=nullptr;
        trace.measure(visible,*memory);
        trace={};
    }
    if (visible<320 && fo2RaceSceneVisible() && ++visible%80==0) {
        trace.queries.reserve(131072);
        sceneReadTrace=&trace;
        traceSceneReads.store(true,std::memory_order_relaxed);
    }
}
