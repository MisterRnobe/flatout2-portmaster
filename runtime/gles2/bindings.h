#pragma once
#include "../render/group_execution.h"
#include "../render/shader_capture.h"
#include "../render/pixel_input.h"

namespace fo2render::gles2 {
struct Program final : BackendPipelineResource {
    Bytes source;
    VertexLayout layout;
    ProgramId id;
    Program(StateField field, Bytes bytes, VertexLayout declaration = {})
        : BackendPipelineResource(field), source(std::move(bytes)), layout(std::move(declaration)),
          id{shaderHash(source.data(),source.size()),source.size()} {}
};

struct Resources {
    static ResourceBindings::Texture texture(BackendTexture* raw) {
        if (!raw) return {};
        PixelInfo info{};
        if (!backendPixelInfo({raw->shared_from_this()},info)) return {nullptr,false,false,true};
        return {backendImage(raw),info.descriptor.renderTarget,info.descriptor.depth,false};
    }
    static ResourceBindings::Stream stream(BackendGeometry* raw) {
        return raw ? ResourceBindings::Stream{raw->data,raw->dynamic} : ResourceBindings::Stream{};
    }
    static std::pair<std::shared_ptr<Buffer>,unsigned> indices(BackendGeometry* raw) {
        return {raw ? raw->data : nullptr,raw ? raw->indexBytes : 0u};
    }
    static ProgramId program(BackendPipelineResource* raw) {
        return raw ? static_cast<Program*>(raw)->id : ProgramId{};
    }
    static VertexLayout layout(BackendPipelineResource* raw) {
        return raw ? static_cast<Program*>(raw)->layout : VertexLayout{};
    }
};

struct State : StateValues {
    using Pipeline = std::shared_ptr<BackendPipelineResource>;
    std::array<std::shared_ptr<BackendTexture>,16> textures;
    Pipeline declaration, vs, ps;
    std::shared_ptr<BackendSurface> target, depth;
    void textureSlot(unsigned slot, std::shared_ptr<BackendTexture> texture) {
        sampled.at(slot) = Resources::texture(texture.get());
        textures[slot] = std::move(texture);
    }
    void vertexSlot(Pipeline resource) {
        vertexProgram = Resources::program(resource.get());
        vs = std::move(resource);
    }
    void pixelSlot(Pipeline resource) {
        pixelProgram = Resources::program(resource.get());
        ps = std::move(resource);
    }
    void layoutSlot(Pipeline resource) {
        layout = Resources::layout(resource.get());
        declaration = std::move(resource);
        fvf = 0;
    }
    // Geometry bindings own the shared byte buffer directly.
    std::array<ResourceBindings::Stream,16> streams;
    std::pair<std::shared_ptr<Buffer>,unsigned> indices;
    void streamSlot(unsigned slot, ResourceBindings::Stream stream, uint32_t offset, uint32_t stride) {
        vertices.at(slot) = stream;
        streams[slot] = std::move(stream);
        offsets[slot] = offset;
        strides[slot] = stride;
    }
    void indexSlot(std::pair<std::shared_ptr<Buffer>,unsigned> resource) {
        indices = std::move(resource);
        std::tie(indexBuffer,indexBytes) = indices;
    }
};
}

struct fo2render::MaterialBindings {
    struct Slot {
        std::shared_ptr<BackendTexture> texture;
        std::array<uint32_t,materialSamplerKeys> sampler;
    };
    std::vector<Slot> slots;
    gles2::State::Pipeline vertex,pixel;
};
