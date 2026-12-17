#pragma once
#include <cstdint>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fo2render {
// Frame-local logical storage. Backends resolve aliases before recording.
// The index of a pass is its identity, even when labels repeat.
class FramePlan {
public:
    using Id=uint32_t;
    static constexpr Id external=std::numeric_limits<Id>::max();
    enum class Kind { Image, Buffer };
    enum class Lifetime { Imported, Transient, History };
    enum class Operation { Render, Copy, Compute, Readback, Wait, Submit, Present, Upload };
    enum class Hazard { RAW, WAW, WAR, Order };

    struct Resource {
        Kind kind;
        Lifetime lifetime;
    };
    struct Version {
        Id resource,number;
    };
    struct Read {
        Version version;
        bool sampled,loaded;
    };
    struct Edge {
        Hazard hazard;
        Id source,destination;
        Version before; // version consumed or overwritten, zero for an import
    };
    struct Pass {
        std::string name;
        Operation operation;
        bool sideEffect;
        std::vector<Read> reads;
        std::vector<Version> writes;
    };
    struct Description {
        std::string name;
        Operation operation=Operation::Render;
        bool sideEffect=false;
        std::vector<Id> samples,loads,writes,after;
    };

    // Resource handles start at one. Zero is reserved for order-only edges.
    Id resource(Kind kind,Lifetime lifetime) {
        if (storage.size()>=external-1) throw std::length_error("Too many frame resources");
        storage.push_back({kind,lifetime});
        states.emplace_back();
        return Id(storage.size());
    }

    Id append(const Description& desc) {
        if (nodes.size()>=external) throw std::length_error("Too many frame passes");
        const auto index=Id(nodes.size());
        for (auto src:desc.after)
            if (src>=index) throw std::invalid_argument("Frame order must reference an earlier pass");

        // Consolidate aliases before generating any versions. A load and a
        // sample can observe the same version, followed by one write.
        struct Access { bool sample=false,load=false,write=false; };
        std::map<Id,Access> access;
        for (auto id:desc.samples) access[id].sample=true;
        for (auto id:desc.loads) access[id].load=true;
        for (auto id:desc.writes) access[id].write=true;
        for (const auto& [id,use]:access) {
            if (!id || id>storage.size()) throw std::invalid_argument("Unknown frame resource");
            const auto& r=storage[id-1];
            if (use.load && r.kind!=Kind::Image)
                throw std::invalid_argument("Attachment load requires an image");
            if ((use.sample || use.load) && r.lifetime==Lifetime::Transient && !states[id-1].version)
                throw std::invalid_argument("Read before first transient write");
        }

        const auto op=desc.operation;
        const bool effect=desc.sideEffect || op==Operation::Present || op==Operation::Submit ||
                          op==Operation::Readback || op==Operation::Wait;
        nodes.push_back({desc.name,op,effect,{},{}});
        auto& pass=nodes.back();
        for (auto src:desc.after) links.push_back({Hazard::Order,src,index,{0,0}});
        for (const auto& [id,use]:access) {
            if (!use.sample && !use.load) continue;
            auto& state=states[id-1];
            const Version input{id,state.version};
            pass.reads.push_back({input,use.sample,use.load});
            links.push_back({Hazard::RAW,state.writer,index,input});
            if (!use.write) state.readers.push_back(index);
        }
        for (const auto& [id,use]:access) {
            if (!use.write) continue;
            auto& state=states[id-1];
            const Version prior{id,state.version};
            if (state.writer!=external) links.push_back({Hazard::WAW,state.writer,index,prior});
            for (auto reader:state.readers) links.push_back({Hazard::WAR,reader,index,prior});
            state.readers.clear();
            state.writer=index;
            pass.writes.push_back({id,++state.version});
            if (storage[id-1].lifetime==Lifetime::History) pass.sideEffect=true;
        }
        return index;
    }

    bool written(Id id) const { return states.at(id-1).version!=0; }
    const std::vector<Resource>& resources() const { return storage; }
    const std::vector<Pass>& passes() const { return nodes; }
    const std::vector<Edge>& edges() const { return links; }

private:
    struct State {
        Id version=0,writer=external;
        std::vector<Id> readers;
    };
    std::vector<Resource> storage;
    std::vector<State> states;
    std::vector<Pass> nodes;
    std::vector<Edge> links;
};
}
