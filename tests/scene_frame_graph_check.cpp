#include "../runtime/render/frame_graph.h"
#include <cassert>
#include <vector>

int main() {
    using namespace fo2render;
    using P=FrameGraph::Pass;
    std::vector<P> order;
    auto visit=[&](P p){order.push_back(p);};
    for (int flags=0;flags<32;++flags) {
        order.clear();
        resolveGraph(flags&1,flags&2,flags&4,flags&8,flags&16,visit);
        std::vector<P> expected;
        if (flags&1) expected.push_back(P::Exposure);
        if (flags&2) expected.push_back(P::Bloom);
        expected.push_back(P::Resolve);
        if (flags&28) expected.push_back(flags&4 ? P::MetalFX : flags&8 ? P::Temporal : P::Spatial);
        assert(order==expected);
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
    graph.depends(P::Debug,P::Bloom);
    order.clear();
    graph.run(P::Present,visit);
    assert((order==std::vector<P>{P::Overlay,P::Capture,P::Present}));
    graph.depends(P::Overlay,P::Present);
    order.clear();
    try { graph.run(P::Present,visit); assert(false); }
    catch (const std::logic_error&) { assert(order.empty()); }
}
