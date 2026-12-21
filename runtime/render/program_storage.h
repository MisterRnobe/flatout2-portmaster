#pragma once
#include "geometry_storage.h"
#include "state_fields.h"
#include "vertex_layout.h"

namespace fo2render {
struct MaterialBindings;
inline constexpr unsigned materialSamplerKeys=12;
}
struct BackendPipelineResource : std::enable_shared_from_this<BackendPipelineResource> {
    explicit BackendPipelineResource(fo2render::StateField f) : field(f) {}
    const fo2render::StateField field;
};
struct BackendGeometry : fo2render::GeometryStorage {
    using GeometryStorage::GeometryStorage;
};
// indexBytes is zero for a vertex stream, two or four for an index stream.
std::shared_ptr<BackendGeometry> backendAllocateGeometry(uint32_t bytes,unsigned indexBytes,bool dynamic);

// The layout is ready for drawing. Keep opaque source bytes for exact queries.
std::shared_ptr<BackendPipelineResource> backendAllocateDeclaration(fo2render::VertexLayout,fo2render::Bytes);
std::shared_ptr<BackendPipelineResource> backendAllocateProgram(fo2render::Bytes,bool vertex);
const fo2render::Bytes& backendProgramSource(const BackendPipelineResource&);
fo2render::MaterialBindings* backendCreateMaterialBindings(unsigned slots,const std::vector<uint32_t>& vertex,
                                                         const std::vector<uint32_t>& pixel);
fo2render::ProgramPair backendMaterialPrograms(const fo2render::MaterialBindings*);
bool backendVerifyMaterialPrograms(const fo2render::MaterialBindings*,const std::vector<uint32_t>& vertex,
                                   const std::vector<uint32_t>& pixel);
void backendDestroyMaterialBindings(fo2render::MaterialBindings*);
