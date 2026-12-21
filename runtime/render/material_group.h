#pragma once
#include "driver_pose.h"
#include "geometry_storage.h"
#include "resolved_object.h"
#include <array>
#include <cstring>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace fo2render {
struct GroupUpload {
    GeometryStorage* geometry;
    const void* data;
    uint32_t offset,bytes;
    bool discard;

    void apply() const {
        if (auto* s=geometryMetrics()) s->storage+=bytes;
        if (!geometry || !geometry->upload(offset,data,bytes,discard))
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
template<class Texture>
struct SamplingOverrides {
    std::array<std::optional<std::shared_ptr<Texture>>,4> textures{};
    ObjectPipeline pipeline;
    template<class Resources>
    void apply(DrawState& state,const Resources& resources) const {
        pipeline.resolve(state.pipeline);
        for (unsigned i=0;i<textures.size();++i)
            if (textures[i]) state.sampled[i]=resources.texture(textures[i]->get());
    }
};

template<class Handles>
struct MaterialOverrides {
    ObjectPipeline pipeline;
    std::array<std::optional<typename Handles::Texture*>,16> textures{};
    std::optional<typename Handles::Pipeline*> vertex,pixel,layout;
};
template<class Geometry>
struct GeometryOverrides {
    struct Stream { Geometry* buffer; uint32_t offset,stride; };
    std::optional<Stream> vertices;
    std::optional<Geometry*> indices;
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
template<class Handles>
struct MaterialObject {
    fo2scene::MaterialBatch range;
    GeometryOverrides<typename Handles::Geometry> geometry;
    unsigned material=0,firstSlice=0,endSlice=0,endUpload=0;
    const SamplingOverrides<typename Handles::Texture>* sampling=nullptr;
    unsigned pose=0; // One-based index into the owning packet.
};

// Handles supplies the consumer's Texture, Pipeline and Geometry types.
// Borrowed resources live through consumption. Item may extend the native
// object with producer metadata without changing how it is resolved.
template<class Handles,class Item=MaterialObject<Handles>>
struct MaterialGroup {
    std::vector<MaterialOverrides<Handles>> materials;
    std::vector<MaterialSlice> slices;
    std::vector<GroupUpload> uploads;
    std::vector<Item> objects;
    std::vector<DriverPose> poses;
    fo2scene::MaterialTraversal traversal=fo2scene::MaterialTraversal::Ordinary;
    bool publishState=true; // Captured single draws have no state side effects.
    bool validSingle() const {
        return !publishState && objects.size()==1 && uploads.empty() &&
               !objects.front().endUpload && objects.front().range.triangles;
    }
};

// The builder stores cumulative overrides since the last packet boundary.
// Resolve each object against the SAME pass, including after a partial
// matrix update. The backend maps storage handles to native resources.
template<class Handles,class Item,class Resources>
ResolvedObject resolveObject(const DrawState& bindings,const MaterialState& properties,
                             const MaterialGroup<Handles,Item>& group,const MaterialObject<Handles>& item,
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
template<class Handles,class Item,class Resources>
ResolvedObject resolveSingle(const DrawState& bindings,const MaterialState& properties,
                             const MaterialGroup<Handles,Item>& group,const Resources& resources) {
    if (!group.validSingle())
        throw std::logic_error("Invalid single object packet");
    return resolveObject(bindings,properties,group,group.objects.front(),resources);
}

}
