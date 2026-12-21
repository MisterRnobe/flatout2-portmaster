#pragma once
#include "backend_storage.h"
#include "capabilities.h"
#include "material.h"
#include <memory>
#include <vector>

namespace fo2render {
using Bytes = std::vector<uint8_t>;
struct Image {
  MaterialCue trackMaterial=MaterialCue::Unknown;
  std::shared_ptr<Image> parent;
  uint32_t baseLevel = 0, baseFace = 0;
  uint32_t width = 1, height = 1, levels = 1, faces = 1;
  bool depth = false, stencil = false;
  uint64_t version = 1;
  std::vector<Bytes> rgba;
  // Compressed blocks are read-only sampled images. Keep the underlying blocks
  // alive even when only a scene image remains.
  using Blocks = BlockFormat;
  Blocks blockFormat=Blocks::BC1;
  std::shared_ptr<const std::vector<Bytes>> blocks;
  BackendStorage<GPUImage> allocation;
};

// Treat sibling views as overlapping, including distinct faces and mips.
// Sampling a whole texture can access any one of them.
inline bool aliasesImage(const std::shared_ptr<Image>& a,const std::shared_ptr<Image>& b) {
  if (!a || !b) return false;
  auto root=[](const Image* p) {
    while (p->parent) p=p->parent.get();
    return p;
  };
  return root(a.get())==root(b.get());
}
}
