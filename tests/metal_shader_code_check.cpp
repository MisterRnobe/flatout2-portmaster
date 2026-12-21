#include "../runtime/d3d9_metal/shader_code.h"
#include <cassert>

namespace fo2render { struct GPUShader {}; }
using namespace fo2render;

int main() {
    Shader shader;
    const std::string first = "oPos.x = dot(v0, c0);";
    const auto text = first + "oPos.y = dot(v0, c1);oPos.z = dot(v0, c2);oPos.w = dot(v0, c3);";
    setMetalSource(shader, text);
    assert(shader.linearPosition && shader.hash == shaderHash(text.data(), text.size()));
    shader.allocation.set(std::make_shared<GPUShader>());
    std::weak_ptr<GPUShader> compiled = shader.allocation.get();
    shader.waterVariant = shader.materialVariant = shader.quadVariant = std::make_shared<Shader>();
    Shader variant = shader;
    assert(variant.code == shader.code && !variant.allocation.get());
    setMetalSource(variant, text + first);
    assert(!variant.linearPosition && variant.hash != shader.hash);
    assert(!variant.materialVariant && !variant.waterVariant && !variant.quadVariant);
    assert(shader.linearPosition && metalSource(shader) == text && !compiled.expired());
    setMetalSource(shader, first);
    assert(compiled.expired() && !shader.linearPosition);
    assert(metalSource(variant) == text + first);
}
