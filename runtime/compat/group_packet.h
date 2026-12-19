#pragma once
#include "backend.h"
#include "../render/material_state.h"
#include "../render/driver_pose.h"
#include "../render/resolved_object.h"
#include "../scene/material_batch.h"
#include "../render/geometry_metrics.h"
#include <optional>
#include <stdexcept>
#include <variant>

namespace fo2render {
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
    std::optional<CullMode> cull;
    std::optional<bool> alphaEnabled;
    std::optional<Compare> alphaCompare;
    std::optional<float> alphaReference;
    struct Sampling {
        std::array<std::optional<AddressMode>,3> address;
        std::optional<bool> minLinear,magLinear,mipLinear,mipEnabled,srgb;
        std::optional<float> bias,minLod,anisotropy;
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
        if (alphaEnabled) p.alpha.enabled=*alphaEnabled;
        if (alphaCompare) p.alpha.compare=*alphaCompare;
        if (alphaReference) p.alpha.reference=*alphaReference;
        for (unsigned i=0;i<sampling.size();++i) {
            const auto& s=sampling[i];
            auto& out=p.samplers[i];
            for (unsigned k=0;k<3;++k) if (s.address[k]) out.address[k]=*s.address[k];
            if (s.minLinear) out.minLinear=*s.minLinear;
            if (s.magLinear) out.magLinear=*s.magLinear;
            if (s.mipLinear) out.mipLinear=*s.mipLinear;
            if (s.mipEnabled) out.mipEnabled=*s.mipEnabled;
            if (s.bias) out.lodBias=*s.bias;
            if (s.minLod) out.minLod=*s.minLod;
            if (s.anisotropy) out.maxAnisotropy=*s.anisotropy;
            if (s.srgb) {
                if (*s.srgb) p.srgbMask|=1u<<i;
                else p.srgbMask&=~(1u<<i);
            }
        }
    }
};

// Shared by the draws of one material selection. Absent slots inherit the
// pass. A present null owner explicitly unbinds that texture.
struct MaterialSampling {
    std::array<std::optional<std::shared_ptr<BackendTexture>>,4> textures{};
    ObjectPipeline pipeline;
    template<class Resources>
    void apply(DrawState& state,const Resources& resources) const {
        pipeline.resolve(state.pipeline);
        for (unsigned i=0;i<textures.size();++i)
            if (textures[i]) state.sampled[i]=resources.texture(textures[i]->get());
    }
};

struct ObjectMaterial {
    ObjectPipeline pipeline;
    std::array<std::optional<BackendTexture*>,16> textures{};
    std::optional<BackendPipelineResource*> vertex,pixel,layout;
};
struct ObjectGeometry {
    struct Stream { BackendGeometry* buffer; uint32_t offset,stride; };
    std::optional<Stream> vertices;
    std::optional<BackendGeometry*> indices;
};
struct UnmappedSpan {
    bool vertex;
    unsigned offset,count;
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
    unsigned material,firstGap,endGap,firstSlice,endSlice,endUpload;
    const MaterialSampling* sampling=nullptr;
    unsigned pose=0; // One-based index into the owning packet.
};
struct GroupPacket {
    std::vector<ObjectMaterial> materials;
    // Final exact values for compatibility queries only. Material objects
    // use typed pipeline fields and never carry numeric raster/sampler keys.
    struct Key { uint32_t slot,key,value; };
    std::vector<Key> raster,samplers;
    std::vector<UnmappedSpan> gaps;
    std::vector<MaterialSlice> slices;
    std::vector<GroupUpload> uploads;
    std::vector<SceneObject> objects;
    std::vector<DriverPose> poses;
    unsigned inputs=0;
    fo2scene::MaterialTraversal traversal=fo2scene::MaterialTraversal::Ordinary;
    bool projection=false,driver=false,sprites=false,water=false;
    bool capturesDefaults() const {
        return projection || driver || sprites || water || traversal!=fo2scene::MaterialTraversal::Ordinary;
    }
    bool publishState=true; // Captured single draws have no state side effects.
};

// The builder stores cumulative overrides since the last packet boundary.
// Resolve each object against the SAME pass, including after a partial
// matrix update. The backend maps storage handles to native resources.
template<class Resources>
ResolvedObject resolveObject(const DrawState& bindings,const MaterialState& properties,
                             const GroupPacket& group,const SceneObject& item,
                             const Resources& resources) {
    ResolvedObject out{bindings,properties,item.range};
    const auto& m=group.materials[item.material];
    auto& b=out.bindings;
    m.pipeline.resolve(b.pipeline);
    for (unsigned i=0;i<m.textures.size();++i)
        if (m.textures[i]) b.sampled[i]=resources.texture(*m.textures[i]);
    if (item.sampling) item.sampling->apply(b,resources);
    if (m.layout) b.layout=resources.layout(*m.layout);
    if (m.vertex) b.vertexProgram=resources.program(*m.vertex);
    if (m.pixel) b.pixelProgram=resources.program(*m.pixel);
    if (const auto& stream=item.geometry.vertices) {
        b.vertices[0]=resources.stream(stream->buffer);
        b.offsets[0]=stream->offset;
        b.strides[0]=stream->stride;
    }
    if (item.geometry.indices) {
        auto index=resources.indices(*item.geometry.indices);
        b.indexBuffer=std::move(index.first);
        b.indexBytes=index.second;
    }
    const auto* pose=item.pose ? &group.poses.at(item.pose-1) : nullptr;
    for (auto i=item.firstSlice;i<item.endSlice;++i) {
        const auto& slice=group.slices[i];
        if (!pose || !pose->covers(slice.offset,slice.bytes)) slice.apply(out.properties);
    }
    if (pose) pose->apply(out.properties);
    return out;
}

// Only the ordered FIFO boundary may merge a single with inherited state.
// A single cannot contain an upload or publish compatibility state.
template<class Resources>
ResolvedObject resolveSingle(const DrawState& bindings,const MaterialState& properties,
                             const GroupPacket& group,const Resources& resources) {
    if (group.publishState || group.objects.size()!=1 || !group.uploads.empty() ||
        group.objects.front().endUpload || !group.objects.front().range.triangles)
        throw std::logic_error("Invalid single object packet");
    return resolveObject(bindings,properties,group,group.objects.front(),resources);
}

// Both mesh submissions and material objects reach the same scene endpoint.
// Frame storage owns the payloads until the Present fence.
struct MeshPacket {
    const fo2scene::Submission* submission;
    const fo2scene::PreparedGeometry* prepared;
    const RasterPass& pass;
};
struct MaterialChecks {
    unsigned singles=0,singleFallbacks=0;
    unsigned water=0,pools=0,bases=0;
    unsigned candidates=0,sprites=0,additive=0,alpha=0,strips=0;
    unsigned frontend=0,hud=0,overlays=0,visibility=0;
    unsigned shadow=0,modulate=0,reverse=0,forward=0;
    unsigned drivers=0,masks=0,poses=0,bones=0;
};
struct ObjectPacket {
    const GroupPacket& group;
    const MaterialDefaults* defaults;
    MaterialChecks* checks;
};
struct SinglePacket {
    const GroupPacket& group; // Graph ordering and compatibility diagnostics only.
    const ResolvedObject& object;
    MaterialChecks* checks;
};
using ScenePacket=std::variant<MeshPacket,ObjectPacket,SinglePacket>;
}

fo2render::ResolvedObject backendResolveSingle(fo2render::CommandContext*,const fo2render::GroupPacket&);
fo2render::MaterialDefaults backendMaterialDefaults(fo2render::CommandContext*);
bool fo2DrawScene(fo2render::CommandContext*,const fo2render::ScenePacket&);
