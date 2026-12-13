#pragma once
#include "../render/commands.h"

// Shader bytecode translation belongs to the compatibility adapter and
// developer fixtures. Native render commands only carry resolved programs.
namespace fo2render {
std::shared_ptr<Shader> translateShader(const std::vector<uint8_t> &, bool,
                                        uint32_t colorMask = 0,
                                        uint32_t cubeMask = 0,
                                        bool vertexFog = false);
Bytes packConstants(const Shader &, const float *, const int32_t *,
                    const uint32_t *);
} // namespace fo2render
