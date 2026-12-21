#include "bindings.h"

using namespace fo2render;

std::shared_ptr<BackendGeometry> backendAllocateGeometry(uint32_t bytes, unsigned indexSize, bool dynamic) {
    if (!bytes || (indexSize && indexSize != 2 && indexSize != 4)) return {};
    return std::make_shared<BackendGeometry>(bytes,indexSize,dynamic);
}

std::shared_ptr<BackendPipelineResource> backendAllocateDeclaration(VertexLayout layout, Bytes source) {
    return std::make_shared<gles2::Program>(StateField::Declaration,std::move(source),std::move(layout));
}

std::shared_ptr<BackendPipelineResource> backendAllocateProgram(Bytes bytes, bool vertex) {
    return std::make_shared<gles2::Program>(vertex ? StateField::VertexProgram : StateField::PixelProgram,
                                             std::move(bytes));
}

const Bytes& backendProgramSource(const BackendPipelineResource& resource) {
    return static_cast<const gles2::Program&>(resource).source;
}

MaterialBindings* backendCreateMaterialBindings(unsigned slots, const std::vector<uint32_t>& vertex,
                                                const std::vector<uint32_t>& pixel) {
    if (slots > 16 || pixel.empty()) throw std::invalid_argument("Invalid GLES2 material");
    auto program = [](const auto& words, bool vs) {
        Bytes bytes(words.size()*sizeof(uint32_t));
        std::memcpy(bytes.data(),words.data(),bytes.size());
        return backendAllocateProgram(std::move(bytes),vs);
    };
    auto bindings = std::make_unique<MaterialBindings>();
    bindings->slots.resize(slots);
    if (!vertex.empty()) bindings->vertex = program(vertex,true);
    bindings->pixel = program(pixel,false);
    return bindings.release();
}

ProgramPair backendMaterialPrograms(const MaterialBindings* bindings) {
    return {bindings->vertex.get(),bindings->pixel.get()};
}

bool backendVerifyMaterialPrograms(const MaterialBindings* bindings,const std::vector<uint32_t>& vertex,
                                   const std::vector<uint32_t>& pixel) {
    auto matches = [](const auto& program,const auto& words) {
        if (!program) return words.empty();
        const auto& bytes = backendProgramSource(*program);
        return bytes.size() == words.size()*sizeof(uint32_t) &&
               std::memcmp(bytes.data(),words.data(),bytes.size()) == 0;
    };
    return bindings && matches(bindings->vertex,vertex) && matches(bindings->pixel,pixel);
}

void backendDestroyMaterialBindings(MaterialBindings* bindings) { delete bindings; }
