#pragma once
#include "backend.h"
#include "material_state.h"
#include "pipeline_state.h"
#include "../scene/material_batch.h"
#include "geometry_metrics.h"
#include <optional>
#include <stdexcept>
#include <variant>

namespace fo2render {
struct GroupBindings {
    MaterialBindings* bindings=nullptr;
    bool restore=false;
};
struct GroupUpload {
    BackendGeometry* geometry;
    const void* data;
    uint32_t offset,bytes;
    bool discard;

    void apply() const {
        if (auto* s=geometryMetrics()) s->storage+=bytes;
        if (!geometry->upload(offset,data,bytes,discard))
            throw std::runtime_error("Invalid queued geometry upload");
    }
};

// A material describes overrides relative to the pass at entry. An absent
// binding inherits the pass, whereas a present null binding explicitly clears it.
struct ObjectPipeline {
    std::optional<Blend> source,destination;
    std::optional<bool> blend,depthWrite;
    std::optional<Compare> depthCompare;
    std::optional<uint32_t> cull;
    std::array<std::optional<float>,3> alpha;
    struct Sampling {
        std::array<std::optional<uint32_t>,3> address;
        std::optional<bool> minLinear,magLinear,mipLinear,mipEnabled;
    };
    std::array<Sampling,4> sampling;

    void resolve(PipelineState& p) const {
        auto& r=p.raster;
        if (source) r.src=*source;
        if (destination) r.dst=*destination;
        if (blend) r.blendOn=*blend;
        if (depthWrite) r.depthWrite=*depthWrite;
        if (depthCompare) r.depthCompare=*depthCompare;
        if (cull) r.cull=*cull;
        for (unsigned i=0;i<alpha.size();++i) if (alpha[i]) p.alphaFog[i]=*alpha[i];
        for (unsigned i=0;i<sampling.size();++i) {
            const auto& s=sampling[i];
            auto& out=p.samplers[i];
            for (unsigned k=0;k<3;++k) if (s.address[k]) out.address[k]=*s.address[k];
            if (s.minLinear) out.minLinear=*s.minLinear;
            if (s.magLinear) out.magLinear=*s.magLinear;
            if (s.mipLinear) out.mipLinear=*s.mipLinear;
            if (s.mipEnabled) out.mipEnabled=*s.mipEnabled;
        }
    }
};

struct ObjectMaterial {
    ObjectPipeline pipeline;
    // Original values only for compatibility queries and saved bindings.
    struct Key { uint32_t slot,key,value; };
    std::vector<Key> raster,samplers;
    std::array<std::optional<BackendTexture*>,16> textures{};
    std::optional<BackendPipelineResource*> vertex,pixel,layout;
};
struct ObjectGeometry {
    struct Stream { BackendGeometry* buffer; uint32_t offset,stride; };
    std::optional<Stream> vertices;
    std::optional<BackendGeometry*> indices;
};
struct ParameterSpan {
    bool vertex;
    unsigned first,count;
    const float* rows;
};
// Byte ranges in the native material structure, including independent
// destinations when a shader constant serves multiple material properties.
struct MaterialSlice {
    unsigned offset,bytes;
    const float* source;
    void apply(MaterialState& material) const {
        std::memcpy(reinterpret_cast<unsigned char*>(&material)+offset,source,bytes);
    }
};
struct SceneObject {
    fo2scene::MaterialBatch range;
    ObjectGeometry geometry;
    unsigned material,firstSpan,endSpan,firstSlice,endSlice,endUpload;
    // A pass boundary may have only compatibility output and no geometry.
    GroupBindings boundary;
};
struct GroupPacket {
    std::vector<ObjectMaterial> materials;
    std::vector<ParameterSpan> parameters;
    std::vector<MaterialSlice> slices;
    std::vector<GroupUpload> uploads;
    std::vector<SceneObject> objects;
    unsigned inputs=0;
    bool publishState=true; // Captured single draws have no state side effects.
};

// Both mesh submissions and material objects reach the same scene endpoint.
// Frame storage owns the payloads until the Present fence.
using ScenePacket=std::variant<const fo2scene::Submission*,const GroupPacket*>;
}

bool fo2DrawScene(fo2render::CommandContext*,const fo2render::ScenePacket&);
