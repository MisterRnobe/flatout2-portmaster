#include "geometry_storage.h"

using namespace fo2render;

std::shared_ptr<BackendGeometry> backendAllocateGeometry(uint32_t bytes,unsigned indexBytes,bool dynamic) {
  if (!bytes || (indexBytes && indexBytes!=2 && indexBytes!=4)) return {};
  return std::make_shared<fo2metal::BufferStorage>(bytes,indexBytes,dynamic);
}

std::shared_ptr<BackendPipelineResource> backendAllocateDeclaration(VertexLayout layout,Bytes source) {
  return std::make_shared<fo2metal::DeclarationStorage>(std::move(layout),std::move(source));
}
