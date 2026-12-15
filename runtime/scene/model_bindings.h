#pragma once
#include "live.h"
#include <stdexcept>
#include "../content/model.h"

namespace fo2scene {
// Producer-local. Packet snapshots keep the selected streams alive across
// queue submission, buffer retirement, partial updates and level changes.
class ModelBindings {
    struct Candidate {
        fo2content::Surface range;
        Snapshot vertices,indices;
        uint32_t stride;
        std::weak_ptr<const Resource> lastVertex;
        uint64_t revision=0;
        bool matched=false;
    };
    struct Binding {
        std::weak_ptr<const Resource> owner;
        uint64_t revision=0;
        std::unordered_multimap<uint32_t,Candidate> byStart;
    };
    fo2content::Pack& pack;
    fo2content::ModelIndex catalog;
    std::unordered_map<const Resource*,Binding> bindings;
    std::map<fo2content::Digest,std::weak_ptr<const Resource>> shared;

    Snapshot intern(fo2content::Stream& stream) {
        auto& weak=shared[pack.fingerprint(stream.bytes.data(),stream.bytes.size())];
        if (auto resource=weak.lock(); resource && resource->index==(stream.type==fo2content::Indices) &&
            resource->bytes==stream.bytes) return resource;
        auto resource=std::make_shared<Resource>();
        resource->index=stream.type==fo2content::Indices;
        resource->bytes=std::move(stream.bytes);
        weak=resource;
        return resource;
    }

    Binding resolve(const Snapshot& indices) {
        Binding binding{indices,indices->revision,{}};
        auto sources=catalog.find(pack,indices->bytes);
        if (!sources) return binding;
        for (const auto& digest:*sources) {
            auto model=fo2content::readModel(pack,digest);
            if (!model) continue;
            std::vector<Snapshot> streams(model->streams.size());
            for (const auto& surface:model->surfaces) {
                auto& ib=streams[surface.indexStream];
                auto& vb=streams[surface.vertexStream];
                if (!ib) {
                    auto& stream=model->streams[surface.indexStream];
                    if (stream.bytes!=indices->bytes) continue;
                    ib=intern(stream);
                }
                auto& vertices=model->streams[surface.vertexStream];
                if (!vb) vb=intern(vertices);
                binding.byStart.emplace(surface.firstIndex,Candidate{surface,vb,ib,vertices.stride,{}});
            }
        }
        return binding;
    }
public:
    explicit ModelBindings(fo2content::Pack& source):pack(source),catalog(source) {}
    void prune() {
        for (auto it=bindings.begin();it!=bindings.end();) {
            if (it->second.owner.expired()) it=bindings.erase(it);
            else ++it;
        }
    }
    enum class Hit { None, Indices, Both };
    Hit bind(Item& item) {
        if (!item.index || item.index->dynamic || !item.mesh.ib || pack.empty()) return Hit::None;
        auto& binding=bindings[item.index.get()];
        if (binding.owner.expired() || binding.revision!=item.index->revision)
            binding=resolve(item.index);
        const auto& m=item.mesh;
        auto [begin,end]=binding.byStart.equal_range(m.start);
        Snapshot indices;
        for (auto it=begin;it!=end;++it) {
            auto& candidate=it->second;
            const auto& r=candidate.range;
            if (candidate.stride!=m.stride || r.firstVertex!=m.minimum || r.vertexCount!=m.vertices ||
                r.indexCount!=item.count() || r.strip!=m.strip) continue;
            indices=candidate.indices;
            // Keep posed, CPU-updated and per-instance damage streams intact.
            // A shared index buffer alone cannot establish vertex identity.
            if (!item.vertex || !m.vb || item.vertex->dynamic || m.base) continue;
            const size_t offset=size_t(r.firstVertex)*m.stride;
            const size_t bytes=size_t(r.vertexCount)*m.stride;
            const auto& live=item.vertex->bytes;
            // Resources::upload bumps the revision even for in-place writes.
            // A weak owner disambiguates a recycled allocation at the same address.
            if (candidate.lastVertex.lock()!=item.vertex || candidate.revision!=item.vertex->revision) {
                candidate.lastVertex=item.vertex;
                candidate.revision=item.vertex->revision;
                candidate.matched=offset<=live.size() && bytes<=live.size()-offset &&
                    !std::memcmp(live.data()+offset,candidate.vertices->bytes.data()+offset,bytes);
            }
            if (!candidate.matched) continue;
            item.vertex=candidate.vertices;
            item.index=indices;
            return Hit::Both;
        }
        if (!indices) return Hit::None;
        item.index=std::move(indices);
        return Hit::Indices;
    }

    struct Counts {
        unsigned pairs=0, indicesOnly=0, layered=0;
        void add(Counts other) {
            pairs+=other.pairs;
            indicesOnly+=other.indicesOnly;
            layered+=other.layered;
        }
    };
    Counts bind(Packet& packet,bool verify) {
        Counts counts;
        if (pack.empty() || isSpring(packet.material.part)) return counts;
        for (auto& item:packet.items) {
            if (!item.motionKey) continue;
            Snapshot v,i;
            if (verify) { v=item.vertex; i=item.index; }
            const auto hit=bind(item);
            if (hit==Hit::None) continue;
            if (verify) {
                const auto offset=size_t(item.first())*item.mesh.stride;
                const auto size=size_t(item.mesh.vertices)*item.mesh.stride;
                if (!item.valid() || i->bytes!=item.indices() ||
                    (v!=item.vertex && (!v || offset>v->bytes.size() || size>v->bytes.size()-offset ||
                     std::memcmp(v->bytes.data()+offset,item.vertices().data()+offset,size))))
                    throw std::runtime_error("Cooked geometry mismatch");
            }
            if (hit==Hit::Both) ++counts.pairs;
            else ++counts.indicesOnly;
            if (packet.material.surface.layered) ++counts.layered;
        }
        return counts;
    }
};
}
