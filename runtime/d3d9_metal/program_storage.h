#pragma once
#include "geometry_storage.h"
#include "../render/shader_capture.h"
#ifndef FO2_NATIVE_ONLY
#include "shader_translation.h"
#endif
#include <map>

namespace fo2metal {
struct TextureData;
struct ShaderStorage final : PipelineStorage<ShaderStorage> {
  const Bytes bytecode;
  const bool vertex;
  const uint64_t codeHash;
#ifndef FO2_NATIVE_ONLY
  std::map<uint64_t, std::shared_ptr<Shader>> variants;
#endif
  ShaderStorage(Bytes bytes, bool v)
      : PipelineStorage(v ? StateField::VertexProgram : StateField::PixelProgram),
        bytecode(std::move(bytes)), vertex(v),codeHash(shaderHash(bytecode.data(),bytecode.size())) {
    captureShader(bytecode.data(), bytecode.size());
  }
#ifndef FO2_NATIVE_ONLY
  std::shared_ptr<Shader> translated(uint32_t colors, uint32_t cubes,
                                     bool fog = false) {
    if (vertex)
      cubes = 0;
    else
      colors = 0;
    uint64_t key = colors | (uint64_t(cubes) << 32) | (uint64_t(fog) << 48);
    auto &result = variants[key];
    if (!result)
      result = translateShader(bytecode, vertex, colors, cubes, fog);
    return result;
  }
#endif
};
}

struct fo2render::MaterialBindings {
  struct Slot {
    std::shared_ptr<fo2metal::TextureData> texture;
    std::array<uint32_t,materialSamplerKeys> sampler;
  };
  std::vector<Slot> slots;
  std::shared_ptr<fo2metal::ShaderStorage> vertex,pixel;
};
