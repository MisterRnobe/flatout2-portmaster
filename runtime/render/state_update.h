#pragma once
#include <cstdint>

namespace fo2render {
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
