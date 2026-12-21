#pragma once
#include "../render/state_update.h"

namespace fo2guest {
// Read just the receiver until its interface and table have been checked.
constexpr uint32_t setupWords(uint32_t kind,uint32_t method) {
    if (kind==1) {
        switch (method) {
        case 4:return 1;
        case 5:case 14:return 4;
        case 6:return 3;
        case 7:return 5;
        case 9:return 6;
        case 10:case 11:case 16:return 7;
        default:return 0;
        }
    }
    if (kind==2) {
        switch (method) {
        case 4:case 5:case 60:return 1;
        case 7:case 70:return 2;
        case 86:case 91:case 106:return 3;
        default:return 0;
        }
    }
    if (kind==8 || kind==9) return method==3 ? 2 : method==4 ? 3 : 0;
    return 0;
}
// Only combinations implemented by the surface producer have an arity.
constexpr uint32_t surfaceWords(uint32_t kind,uint32_t method) {
    if (kind==5) return method==12 ? 2 : method==13 ? 4 : method==14 ? 1 : 0;
    if (kind==3 || kind==4)
        return method==13 ? 1 : method==17 ? 3 : method==18 ? (kind==4 ? 4 : 3) : 0;
    if (kind!=2) return 0;
    switch (method) {
    case 30: return 5;
    case 31: case 32: case 38: return 3;
    case 34: return 6;
    case 36: return 7;
    case 40: return 2;
    default: return 0;
    }
}
constexpr uint32_t resourceWords(uint32_t method) {
    switch (method) {
    case 11: case 19: return 5; // Lock, LockRect
    case 12: return 1;
    case 20: return 2;
    case 23: return 9;
    case 25: return 8;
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
static constexpr StateMethod stateMethod(uint32_t method) {
    using F=fo2render::StateField;
    switch (method) {
#ifdef FO2_D3DX_LIFTED
    case 37:return {F::ColorTarget,3};
    case 39:return {F::DepthTarget,2};
    case 44:return {F::Transform,3};
    case 47:return {F::Viewport,2};
    case 49:return {F::Material,2};
    case 57:return {F::Raster,3};
    case 65:return {F::Texture,3};
    case 67:return {F::TextureStage,4};
    case 87:return {F::Declaration,2};
    case 94:return {F::VertexFloat,4};
    case 109:return {F::PixelFloat,4};
    case 69:return {F::Sampler,4}; // The offline effects compiler still executes lifted D3DX.
#endif
    case 89:return {F::VertexFormat,2};
    case 92:return {F::VertexProgram,2};
    case 96:return {F::VertexInt,4};
    case 98:return {F::VertexBool,4};
    case 100:return {F::Stream,5};
    case 102:return {F::StreamRate,3};
    case 104:return {F::Indices,2};
    case 107:return {F::PixelProgram,2};
    case 111:return {F::PixelInt,4};
    case 113:return {F::PixelBool,4};
    default:return {F::None,0};
    }
}
}
