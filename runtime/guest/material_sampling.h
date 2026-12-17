#pragma once
#include "group_builder.h"

namespace fo2guest {
// Store only writes local to the active effect. The shared pass and its
// redundant-call cache are untouched, including on an empty selection.
class MaterialScope {
    using Sampling=fo2render::MaterialSampling;
    struct Selection {
        const fo2render::MaterialBindings* owner;
        unsigned slots;
        Sampling sampling{};
        std::array<std::array<std::optional<uint32_t>,fo2render::materialSamplerKeys>,4> values{};
        const Sampling* published=nullptr;
    };
    std::vector<Selection> stack;
    std::deque<Sampling> pages[2];
public:
    void begin(const fo2render::MaterialBindings* owner,unsigned slots) {
        if (!slots || slots>4) throw std::logic_error("Invalid material slot count");
        stack.push_back({owner,slots});
    }
    bool active() const { return !stack.empty(); }
    void end(const fo2render::MaterialBindings* owner) {
        if (!active() || stack.back().owner!=owner) throw std::logic_error("Unbalanced material scope");
        stack.pop_back();
    }
    bool accepts(const fo2render::StateUpdate& u) const {
        using F=fo2render::StateField;
        return active() && u.slot<stack.back().slots &&
               (u.field==F::Texture || (u.field==F::Sampler && u.key && u.key<=fo2render::materialSamplerKeys));
    }
    void write(const fo2render::StateUpdate& u,std::shared_ptr<BackendTexture> texture={}) {
        auto& current=stack.back();
        if (u.field==fo2render::StateField::Texture) {
            current.sampling.textures[u.slot]=std::move(texture);
        } else {
            setSampling(current.sampling.pipeline.sampling[u.slot],u);
            current.values[u.slot][u.key-1]=u.value;
        }
        current.published=nullptr;
    }
    const std::shared_ptr<BackendTexture>* texture(unsigned slot) const {
        if (!active() || slot>=stack.back().slots) return nullptr;
        const auto& t=stack.back().sampling.textures[slot];
        return t ? &*t : nullptr;
    }
    const uint32_t* sampler(unsigned slot,unsigned key) const {
        if (!active() || slot>=stack.back().slots || !key || key>fo2render::materialSamplerKeys) return nullptr;
        const auto& v=stack.back().values[slot][key-1];
        return v ? &*v : nullptr;
    }
    const Sampling* publish(unsigned arena) {
        if (!active()) return nullptr;
        auto& current=stack.back();
        if (!current.published) current.published=&pages[arena].emplace_back(current.sampling);
        return current.published;
    }
    void reset(unsigned arena) {
        for (auto& current:stack) current.published=nullptr;
        pages[arena].clear();
    }
};
}
