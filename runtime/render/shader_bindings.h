#pragma once
#include <cstddef>
#include <cstdint>

namespace fo2render {
// Stable identity for material selection. Bytecode and translation caches
// belong to the compatibility adapter and are not needed by native draws.
struct ProgramId {
  uint64_t hash=0;
  size_t bytes=0;
  explicit operator bool() const { return bytes!=0; }
};

struct ShaderBindings {
  ProgramId vertexProgram, pixelProgram;
};
}
