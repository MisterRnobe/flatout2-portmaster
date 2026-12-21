#pragma once
#include <cstdint>

struct BackendPipelineResource;
namespace fo2render {
// State deltas travel in the same FIFO as geometry. Resources are resolved
// before submission. Variable-size data lives in the current frame arena.
enum class StateField : uint32_t {
    None, ColorTarget, DepthTarget, Transform, MultiplyTransform, Viewport, Material,
    Raster, Texture, TextureStage, Sampler, Scissor, Declaration, VertexFormat,
    VertexProgram, PixelProgram, VertexFloat, VertexInt, VertexBool, PixelFloat,
    PixelInt, PixelBool, Stream, StreamRate, Indices
};
struct ProgramPair {
    BackendPipelineResource* vertex=nullptr;
    BackendPipelineResource* pixel=nullptr;
};
}
