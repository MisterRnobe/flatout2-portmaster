#pragma once
#include <array>
#include <cstdint>
#include <stdexcept>

namespace fo2render {
// Each node produces one version of a frame result. Imported attachments
// (scene color, depth, motion and history) are ready at the segment boundary.
// Visit only ancestors of the requested output, once per segment.
class FrameGraph {
public:
    enum class Pass : uint8_t {
        Exposure, Bloom, Resolve, MetalFX, Temporal, Spatial,
        Reflections, Debug, Overlay, Capture, Present, Count
    };
private:
    static constexpr unsigned capacity=unsigned(Pass::Count);
    std::array<uint32_t,capacity> inputs{};
    static constexpr uint32_t bit(Pass p) { return 1u<<unsigned(p); }
    static_assert(capacity<=32);
public:
    void depends(Pass output,Pass input) {
        if (output>=Pass::Count || input>=Pass::Count) throw std::invalid_argument("Invalid frame pass");
        inputs[unsigned(output)]|=bit(input);
    }
    template<class Execute> void run(Pass output,Execute execute) const {
        if (output>=Pass::Count) throw std::invalid_argument("Invalid frame output");
        std::array<Pass,capacity> order{};
        unsigned count=0;
        uint32_t done=0,active=0;
        auto visit=[&](auto& self,Pass p)->void {
            if (done&bit(p)) return;
            if (active&bit(p)) throw std::logic_error("Cycle in frame dependencies");
            active|=bit(p);
            for (unsigned i=0;i<capacity;++i)
                if (inputs[unsigned(p)]&bit(Pass(i))) self(self,Pass(i));
            active&=~bit(p);
            done|=bit(p);
            order[count++]=p;
        };
        visit(visit,output);
        for (unsigned i=0;i<count;++i) execute(order[i]);
    }
};

template<class Execute>
void resolveGraph(bool meter,bool bloom,bool fx,bool temporal,bool spatial,Execute execute) {
    using P=FrameGraph::Pass;
    FrameGraph graph;
    if (meter) graph.depends(P::Resolve,P::Exposure);
    if (bloom) graph.depends(P::Resolve,P::Bloom);
    auto output=fx ? P::MetalFX : temporal ? P::Temporal : spatial ? P::Spatial : P::Resolve;
    if (output!=P::Resolve) graph.depends(output,P::Resolve);
    graph.run(output,execute);
}

template<class Execute>
void presentationGraph(bool debug,bool reflections,bool capture,Execute execute) {
    using P=FrameGraph::Pass;
    FrameGraph graph;
    if (debug) graph.depends(P::Overlay,reflections ? P::Reflections : P::Debug);
    if (capture) graph.depends(P::Capture,P::Overlay);
    graph.depends(P::Present,capture ? P::Capture : P::Overlay);
    graph.run(P::Present,execute);
}
}
