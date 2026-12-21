#include "program_storage.h"
#include <cstring>

using namespace fo2render;

std::shared_ptr<BackendPipelineResource> backendAllocateProgram(Bytes bytes,bool vertex) {
  return std::make_shared<fo2metal::ShaderStorage>(std::move(bytes),vertex);
}
const Bytes& backendProgramSource(const BackendPipelineResource& storage) {
  if (storage.field==StateField::Declaration)
    return static_cast<const fo2metal::DeclarationStorage&>(storage).source;
  return static_cast<const fo2metal::ShaderStorage&>(storage).bytecode;
}

fo2render::MaterialBindings* backendCreateMaterialBindings(unsigned slots,const std::vector<uint32_t>& vertex,
                                                         const std::vector<uint32_t>& pixel) {
  if (slots>16 || pixel.empty()) throw std::invalid_argument("Invalid material bindings");
  // The pack reader verified both token streams. Copy their bounded ranges
  // directly, without scanning for end tokens or allocating guest wrappers.
  auto make=[](const std::vector<uint32_t>& code,bool vs) {
    const auto* data=reinterpret_cast<const uint8_t*>(code.data());
    return std::make_shared<fo2metal::ShaderStorage>(fo2render::Bytes(data,data+code.size()*4),vs);
  };
  auto saved=std::make_unique<fo2render::MaterialBindings>();
  saved->slots.resize(slots);
  if (!vertex.empty()) saved->vertex=make(vertex,true);
  saved->pixel=make(pixel,false);
  return saved.release();
}
fo2render::ProgramPair backendMaterialPrograms(const fo2render::MaterialBindings* saved) {
  return {saved->vertex.get(),saved->pixel.get()};
}
bool backendVerifyMaterialPrograms(const fo2render::MaterialBindings* saved,const std::vector<uint32_t>& vertex,
                                   const std::vector<uint32_t>& pixel) {
  auto matches=[](const auto& owner,const auto& code,bool vs) {
    if (!owner) return vs && code.empty();
    return owner->vertex==vs && owner->bytecode.size()==code.size()*4 &&
           !std::memcmp(owner->bytecode.data(),code.data(),code.size()*4);
  };
  return matches(saved->vertex,vertex,true) && matches(saved->pixel,pixel,false);
}
void backendDestroyMaterialBindings(fo2render::MaterialBindings* saved) { delete saved; }
