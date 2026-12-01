#pragma once
#include "../render/commands.h"
#include "../render/shader_capture.h"
#include <stdexcept>

namespace fo2render {
// Only diagnostics read captures. Game draws supply bytecode directly to D3D9.
inline Bytes loadShaderFixture(uint64_t hash, size_t length, const char* directory = nullptr) {
  if (!directory) directory = std::getenv("FO2_SHADER_FIXTURES");
  if (!directory) directory = "work/metal/shaders";
  char name[32];
  std::snprintf(name, sizeof name, "%016llx.bin", static_cast<unsigned long long>(hash));
  const auto path = std::filesystem::path(directory) / name;
  if (!std::filesystem::exists(path)) {
    std::fprintf(stderr, "[Metal check] No local capture for %s\n", name);
    return {};
  }
  std::ifstream input(path, std::ios::binary);
  Bytes bytes(length);
  if (!input.read(reinterpret_cast<char*>(bytes.data()), length) ||
      input.peek() != std::char_traits<char>::eof() || shaderHash(bytes.data(), length) != hash)
    throw std::runtime_error("Invalid local shader capture: " + path.string());
  return bytes;
}
}
