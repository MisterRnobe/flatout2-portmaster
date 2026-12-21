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
        fo2content::StreamInfo stream;
        Snapshot vertices;
        std::weak_ptr<const Resource> lastVertex;
        uint64_t revision=0;
        bool matched=false;
    };
    struct Binding {
        std::weak_ptr<const Resource> owner;
        uint64_t revision=0;
        Snapshot indices;
        std::unordered_multimap<uint32_t,Candidate> byStart;
    };
    fo2content::Pack& pack;
    fo2content::ModelIndex catalog;
    std::unordered_map<const Resource*,Binding> bindings;
    std::map<fo2content::Digest,std::weak_ptr<const Resource>> shared;

    Snapshot load(const fo2content::StreamInfo& stream) {
        auto& weak=shared[stream.digest];
        if (auto resource=weak.lock(); resource && resource->index==(stream.type==fo2content::Indices) &&
            resource->bytes.size()==stream.size()) return resource;
        auto bytes=pack.read(stream.key(),stream.size());
        if (bytes.size()!=stream.size()) return {};
        auto resource=std::make_shared<Resource>();
        resource->index=stream.type==fo2content::Indices;
        resource->bytes=std::move(bytes);
        weak=resource;
        return resource;
    }

    Binding resolve(const Snapshot& indices) {
        Binding binding{indices,indices->revision,{},{}};
        const auto& bytes=indices->bytes;
        auto id=indices->contentID;
        if (!id) {
            auto key=pack.identify(true,bytes.data(),bytes.size());
            if (!key) return binding;
            id=std::get<4>(*key);
        }
        auto parts=catalog.find(bytes.size(),*id);
        if (!parts) return binding;
        // Never keep a strong reference to the owner used for pruning.
        if (!indices->contentID) {
            binding.indices=load({fo2content::Indices,2,0,uint32_t(bytes.size()/2),*id});
            if (!binding.indices || binding.indices->bytes!=bytes) return binding;
        }
        for (const auto& part:*parts)
            binding.byStart.emplace(part.range.firstIndex,Candidate{part.range,part.vertices,{},{}});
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
            if (candidate.stream.stride!=m.stride || r.firstVertex!=m.minimum || r.vertexCount!=m.vertices ||
                r.indexCount!=item.count() || r.strip!=m.strip) continue;
            indices=binding.indices ? binding.indices : item.index;
            // Keep posed, CPU-updated and per-instance damage streams intact.
            // A shared index buffer alone cannot establish vertex identity.
            if (!item.vertex || !m.vb || item.vertex->dynamic || m.base) continue;
            const size_t offset=size_t(r.firstVertex)*m.stride;
            const size_t bytes=size_t(r.vertexCount)*m.stride;
            const auto& live=item.vertex->bytes;
            if (item.vertex->contentID==candidate.stream.digest && live.size()==candidate.stream.size()) {
                item.index=indices;
                return Hit::Both;
            }
            if (!candidate.vertices) candidate.vertices=load(candidate.stream);
            if (!candidate.vertices) continue;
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
        unsigned pairs=0, indicesOnly=0, layered=0, earlyIndices=0, earlyVertices=0;
        void add(Counts other) {
            pairs+=other.pairs;
            indicesOnly+=other.indicesOnly;
            layered+=other.layered;
            earlyIndices+=other.earlyIndices;
            earlyVertices+=other.earlyVertices;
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
            if (item.index->contentID) ++counts.earlyIndices;
            if (hit==Hit::Both) {
                ++counts.pairs;
                if (item.vertex->contentID) ++counts.earlyVertices;
            }
            else ++counts.indicesOnly;
            if (packet.material.surface.layered) ++counts.layered;
        }
        return counts;
    }
};
}
