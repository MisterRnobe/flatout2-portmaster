#pragma once
#include "buffer_bindings.h"
#include "group_builder.h"

namespace fo2guest {
// Redundant-call filter on the game thread. The game re-sets the same render/sampler/stage states,
// shaders and textures constantly (~18k state calls per race frame); a shadow of what was last queued
// drops repeats before they cost a queue slot and render-thread work. The shadow is forgotten at every
// synchronous call (state blocks, Reset, ...) and every state-block Apply, which change device state
// behind it. Retaining storage prevents address reuse while a binding is known.
template<class T> struct NativeBinding {
    std::shared_ptr<T> storage;
    bool known=false;
    bool redundant(T* next) {
        if (known && storage.get()==next) return true;
        storage=pinStorage(next);
        known=true;
        return false;
    }
};
struct Shadow {
    uint32_t rs[256];bool rsValid[256];
    uint32_t ss[16][16];bool ssValid[16][16];
    std::array<NativeBinding<BackendTexture>,16> textures;
    NativeBinding<BackendPipelineResource> vs,ps,decl;
    uint32_t fvf;
    bool fvfValid;
    void clearResources() {
        textures={};
        vs=ps=decl={};
        fvfValid=false;
    }
    fo2guest::BufferBindings buffers;
    float vsc[256][4];bool vscValid[256];
    float psc[32][4];bool pscValid[32];
};
// Single draws can follow arbitrary FIFO operations. Copy known values from
// the producer cache without publishing them back as state changes. Unknown
// fields (e.g. after a block restore) retain the ordered pass default.
class SingleObjects {
    struct Storage {
        std::vector<std::shared_ptr<void>> owners;
        std::vector<float> rows;
        template<class T> T* pin(const std::shared_ptr<T>& owner) {
            if (owner) owners.push_back(owner);
            return owner.get();
        }
    };
    GroupBuilder builder{false};
    std::deque<Storage> storage;
    size_t used=0;

public:
    const fo2render::GroupPacket* capture(const Shadow& sh,const fo2scene::MaterialBatch& batch,
                                         const fo2render::MaterialSampling* sampling=nullptr,
                                         const DriverPalette* palette=nullptr) {

        using F=fo2render::StateField;
        using U=fo2render::StateUpdate;
        if (used==storage.size()) storage.emplace_back();
        auto& dst=storage[used++];
        const auto& stream=sh.buffers.streams[0];
        if (stream.valid) builder.append(U{F::Stream,0,stream.offset,stream.stride,dst.pin(stream.storage)});
        if (batch.indexed && sh.buffers.indexValid)
            builder.append(U{F::Indices,0,0,0,dst.pin(sh.buffers.indices)});
        auto resource=[&](F field,const auto& binding,unsigned slot=0) {
            if (binding.known) builder.append(U{field,slot,0,0,dst.pin(binding.storage)});
        };
        resource(F::Declaration,sh.decl);
        resource(F::VertexProgram,sh.vs);
        resource(F::PixelProgram,sh.ps);
        for (unsigned i=0;i<sh.textures.size();++i) resource(F::Texture,sh.textures[i],i);
        // Only the fields modeled by ObjectPipeline are object overrides.
        // Viewport, targets and remaining raster fields belong to the pass.
        for (unsigned key:{keys::raster::SRCBLEND,keys::raster::DESTBLEND,keys::raster::ALPHABLENDENABLE,
                           keys::raster::ZWRITEENABLE,keys::raster::ZFUNC,keys::raster::CULLMODE,
                           keys::raster::ALPHATESTENABLE,keys::raster::ALPHAFUNC,keys::raster::ALPHAREF})
            if (sh.rsValid[key]) builder.append(U{F::Raster,0,key,sh.rs[key]});
        for (unsigned i=0;i<4;++i)
            for (unsigned key:{keys::sampler::ADDRESSU,keys::sampler::ADDRESSV,keys::sampler::ADDRESSW,
                               keys::sampler::MINFILTER,keys::sampler::MAGFILTER,keys::sampler::MIPFILTER})
                if (sh.ssValid[i][key]) builder.append(U{F::Sampler,i,key,sh.ss[i][key]});

        // Reserve both banks before exposing pointers to the packet builder.
        auto count=[](const auto& valid) { return std::count(std::begin(valid),std::end(valid),true); };
        dst.rows.clear();
        dst.rows.reserve(4*(count(sh.vscValid)+count(sh.pscValid)));
        auto constants=[&](F field,const auto& bank,const auto& valid) {
            for (unsigned i=0;i<std::size(valid);) {
                if (!valid[i]) { ++i; continue; }
                const auto offset=dst.rows.size();
                const unsigned first=i;
                do {
                    dst.rows.insert(dst.rows.end(),bank[i],bank[i]+4);
                    ++i;
                } while (i<std::size(valid) && valid[i]);
                builder.append(U{field,first,0,i-first,nullptr,dst.rows.data()+offset});
            }
        };
        constants(F::VertexFloat,sh.vsc,sh.vscValid);
        constants(F::PixelFloat,sh.psc,sh.pscValid);
        builder.append(batch,sampling,palette);
        return builder.seal();
    }
    void reset() {
        builder.reset();
        for (size_t i=0;i<used;++i) storage[i].owners.clear();
        used=0;
    }
};
}
