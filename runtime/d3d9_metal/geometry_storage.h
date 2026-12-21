#pragma once
#include "../render/program_storage.h"

namespace fo2metal {
using namespace fo2render;

struct BufferStorage : BackendGeometry, std::enable_shared_from_this<BufferStorage> {
  using BackendGeometry::BackendGeometry;
  virtual ~BufferStorage() = default;
};

template<class T> struct PipelineStorage : BackendPipelineResource {
  std::shared_ptr<T> shared_from_this() {
    return std::static_pointer_cast<T>(BackendPipelineResource::shared_from_this());
  }
  explicit PipelineStorage(StateField field) : BackendPipelineResource{field} {}
};

struct DeclarationStorage final : PipelineStorage<DeclarationStorage> {
  const VertexLayout layout;
  const Bytes source;
  DeclarationStorage(VertexLayout value,Bytes bytes)
      : PipelineStorage(StateField::Declaration),layout(std::move(value)),source(std::move(bytes)) {}
};
}
