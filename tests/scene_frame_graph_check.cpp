#include "../runtime/render/post_graph.h"
#include "../runtime/render/frame_graph.h"
#include <cassert>
#include <vector>

int main() {
    using namespace fo2render;
    using P=FrameGraph::Pass;
    std::vector<P> order;
    auto visit=[&](P p){order.push_back(p);};
    using G=PostGraph;
    using R=G::Route;
    using S=G::Step;
    PostGraphCache cache;
    for (auto route:{R::Direct,R::Spatial,R::Temporal,R::Scale,R::Restore}) {
        for (int flags=0;flags<8;++flags) {
            bool meter=flags&1,bloom=flags&2,masks=flags&4;
            const auto& graph=cache.get(meter,bloom,route,masks);
            std::vector<S> expected,actual;
            if (meter) expected.push_back(S::Meter);
            if (bloom) expected.insert(expected.end(),{S::Extract,S::BlurX,S::BlurY});
            expected.push_back(S::Resolve);
            if (route==R::Spatial) expected.insert(expected.end(),{S::Edges,S::Weights,S::Blend});
            if (route==R::Temporal) expected.push_back(S::Temporal);
            if (route==R::Scale) expected.push_back(S::Scale);
            if (route==R::Scale || route==R::Restore) expected.push_back(S::Restore);
            graph.run([&](S step,const FramePlan::Pass& pass) {
                actual.push_back(step);
                auto reads=[&](G::Slot slot,unsigned version,bool load=false) {
                    for (auto r:pass.reads)
                        if (r.version.resource==slot && r.version.number==version &&
                            r.loaded==load && r.sampled!=load) return true;
                    return false;
                };
                if (step==S::Resolve) {
                    assert(reads(G::Scene,0) && reads(G::Depth,0));
                    assert(reads(G::ExposureOut,1)==meter);
                    assert(reads(G::Highlights,2)==bloom);
                    assert(reads(G::Output,0,true)==(route==R::Direct));
                }
                if (step==S::Meter || step==S::Temporal) assert(pass.sideEffect);
                if (step==S::Blend) assert(reads(G::Resolved,1) && reads(G::WeightMap,1));
                if (step==S::Temporal) assert(reads(G::HistoryIn,0) && reads(G::Motion,0));
                if (step==S::Scale) assert(pass.operation==FramePlan::Operation::Compute);
                if (step==S::Restore) {
                    assert(reads(route==R::Scale ? G::Scaled : G::Resolved,1));
                    assert(reads(G::Vehicle,0)==masks && reads(G::Material,0)==masks);
                    assert(pass.writes.size()==(masks ? 4 : 2));
                }
                if (step==expected.back()) assert(pass.writes.front().resource==G::Output);
            });
            assert(actual==expected);
            assert(&graph==&cache.get(meter,bloom,route,masks));
        }
    }
    for (int flags=0;flags<8;++flags) {
        order.clear();
        presentationGraph(flags&1,flags&2,flags&4,visit);
        std::vector<P> expected;
        if (flags&1) expected.push_back(flags&2 ? P::Reflections : P::Debug);
        expected.push_back(P::Overlay);
        if (flags&4) expected.push_back(P::Capture);
        expected.push_back(P::Present);
        assert(order==expected);
    }
    FrameGraph graph;
    graph.depends(P::Present,P::Overlay);
    graph.depends(P::Present,P::Capture);
    graph.depends(P::Capture,P::Overlay);
    graph.depends(P::Debug,P::Reflections);
    order.clear();
    graph.run(P::Present,visit);
    assert((order==std::vector<P>{P::Overlay,P::Capture,P::Present}));
    graph.depends(P::Overlay,P::Present);
    order.clear();
    try { graph.run(P::Present,visit); assert(false); }
    catch (const std::logic_error&) { assert(order.empty()); }
}
