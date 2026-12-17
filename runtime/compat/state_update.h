#pragma once
#include "../render/view.h"
#include <array>
#include <memory>
#include <cstdint>
#include <cstring>
#include <type_traits>

struct BackendPipelineResource;
struct BackendTexture;
namespace fo2render {
using MaterialTextures=std::array<std::shared_ptr<BackendTexture>,4>;
struct ProgramPair {
    BackendPipelineResource* vertex=nullptr;
    BackendPipelineResource* pixel=nullptr;
};
struct TransformMatrix { float m[4][4]; };
struct SurfaceMaterial {
    struct Color { float r,g,b,a; };
    Color diffuse,ambient,specular,emissive;
    float power;
};
// Payloads in the frame arena may have byte alignment.
template<class T> T readPayload(const void* bytes) {
    static_assert(std::is_trivially_copyable_v<T>);
    T value;
    std::memcpy(&value,bytes,sizeof value);
    return value;
}
// State deltas travel in the same FIFO as geometry. Resources are resolved
// before submission. Variable-size data lives in the current frame arena.
enum class StateField : uint32_t {
    None, ColorTarget, DepthTarget, Transform, MultiplyTransform, Viewport, Material,
    Raster, Texture, TextureStage, Sampler, Scissor, Declaration, VertexFormat,
    VertexProgram, PixelProgram, VertexFloat, VertexInt, VertexBool, PixelFloat,
    PixelInt, PixelBool, Stream, StreamRate, Indices
};
enum class BlockAction : uint16_t { Begin, Finish, Snapshot, Capture, Apply };
enum class StateScope : uint32_t { All, Pixel, Vertex };
struct StateRead {
    StateField field;
    uint32_t slot=0, key=0, count=1;
};
struct StateUpdate {
    StateField field;
    uint32_t slot=0, key=0, value=0;
    void* resource=nullptr;
    const void* data=nullptr;
};
}
