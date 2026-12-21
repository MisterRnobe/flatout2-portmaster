#pragma once
#include "../render/commands.h"
#include "../render/shader_capture.h"
#include <stdexcept>

namespace fo2render {
struct ShaderCode {
    std::string msl;
    explicit ShaderCode(std::string text) : msl(std::move(text)) {}
};

inline const std::string& metalSource(const Shader& shader) {
    if (!shader.code) throw std::runtime_error("Missing Metal shader source");
    return shader.code->msl;
}

// Only the translated linear position family is eligible for the CPU
// trace path. Classify once when publishing code, never on a draw.
inline bool hasLinearPosition(const std::string& source) {
    for (unsigned k = 0; k < 4; ++k) {
        const auto row = std::string("oPos.") + "xyzw"[k] + " = dot(v0, c" + std::to_string(k) + ");";
        const auto at = source.find(row);
        if (at == std::string::npos || source.find(row, at + row.size()) != std::string::npos)
            return false;
    }
    return true;
}

inline void setMetalSource(Shader& shader, std::string text) {
    auto code = std::make_shared<const ShaderCode>(std::move(text));
    shader.linearPosition = hasLinearPosition(code->msl);
    shader.hash = shaderHash(code->msl.data(), code->msl.size());
    shader.code = std::move(code);
    shader.allocation.reset();
    shader.materialVariant.reset();
    shader.waterVariant.reset();
    shader.quadVariant.reset();
}
}
