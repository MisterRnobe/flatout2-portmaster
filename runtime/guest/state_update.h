#pragma once
#include "../render/state_update.h"

namespace fo2guest {
constexpr uint32_t resourceWords(uint32_t method) {
    switch (method) {
    case 11: case 19: return 5; // Lock, LockRect
    case 12: return 1;
    case 20: return 2;
    case 23: return 9;
    case 26: case 27: return 7;
    default: return 0;
    }
}
constexpr uint32_t blockWords(uint32_t token,uint32_t method) {
    switch (method) {
    case 4: case 5: return token==0x7e00b000u+16*method ? 1 : 0;
    case 59: case 60: case 61:
        return token==0x7e002000u+16*method ? (method==59 ? 3 : method==60 ? 1 : 2) : 0;
    default: return 0;
    }
}
struct StateMethod {
    fo2render::StateField field;
    uint32_t words;
};
constexpr StateMethod stateMethod(uint32_t method) {
    using F=fo2render::StateField;
    switch (method) {
    case 37:return {F::ColorTarget,3};
    case 39:return {F::DepthTarget,2};
    case 44:return {F::Transform,3};
    case 46:return {F::MultiplyTransform,3};
    case 47:return {F::Viewport,2};
    case 49:return {F::Material,2};
    case 57:return {F::Raster,3};
    case 65:return {F::Texture,3};
    case 67:return {F::TextureStage,4};
    case 69:return {F::Sampler,4};
    case 75:return {F::Scissor,2};
    case 87:return {F::Declaration,2};
    case 89:return {F::VertexFormat,2};
    case 92:return {F::VertexProgram,2};
    case 94:return {F::VertexFloat,4};
    case 96:return {F::VertexInt,4};
    case 98:return {F::VertexBool,4};
    case 100:return {F::Stream,5};
    case 102:return {F::StreamRate,3};
    case 104:return {F::Indices,2};
    case 107:return {F::PixelProgram,2};
    case 109:return {F::PixelFloat,4};
    case 111:return {F::PixelInt,4};
    case 113:return {F::PixelBool,4};
    default:return {F::None,0};
    }
}
}
