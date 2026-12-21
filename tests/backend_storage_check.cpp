#include "../runtime/render/commands.h"
#include <cassert>
#include <type_traits>

// A stand-alone CPU backend. A different target can supply different
// allocation types without changing any shared command definitions.
namespace fo2render {
struct GPUImage {};
struct GPUBuffer {};
struct GPUShader {};
struct ShaderCode { unsigned program; };
}
using namespace fo2render;

template<class Resource, class Native>
static void checkLifetime() {
    Resource original;
    original.allocation.set(std::make_shared<Native>());
    std::weak_ptr<Native> resident = original.allocation.get();
    Resource copy(original);
    assert(!copy.allocation.get());
    copy.allocation.set(std::make_shared<Native>());
    std::weak_ptr<Native> replaced = copy.allocation.get();
    copy = original;
    assert(replaced.expired() && !copy.allocation.get());
    Resource moved(std::move(original));
    assert(!original.allocation.get() && moved.allocation.get() == resident.lock());
    copy = std::move(moved);
    assert(!moved.allocation.get() && copy.allocation.get() == resident.lock());
    copy.allocation.reset();
    assert(resident.expired());
}

int main() {
    static_assert(!std::is_assignable_v<decltype(Image::allocation)&, decltype(Buffer::allocation)>);
    static_assert(!std::is_assignable_v<decltype(Shader::allocation)&, decltype(Image::allocation)>);
    checkLifetime<Image, GPUImage>();
    checkLifetime<Buffer, GPUBuffer>();
    checkLifetime<Shader, GPUShader>();

    Draw queued;
    std::weak_ptr<GPUImage> image;
    std::weak_ptr<GPUBuffer> buffer;
    std::weak_ptr<GPUShader> shader;
    {
        Draw draw;
        auto parent = std::make_shared<Image>();
        parent->allocation.set(std::make_shared<GPUImage>());
        image = parent->allocation.get();
        draw.color = std::make_shared<Image>();
        draw.color->parent = parent;
        draw.streams[0] = std::make_shared<Buffer>();
        draw.streams[0]->allocation.set(std::make_shared<GPUBuffer>());
        buffer = draw.streams[0]->allocation.get();
        draw.vs = std::make_shared<Shader>();
        draw.vs->code = std::make_shared<const ShaderCode>(ShaderCode{42});
        draw.vs->allocation.set(std::make_shared<GPUShader>());
        shader = draw.vs->allocation.get();
        queued = draw;
    }
    assert(!image.expired() && !buffer.expired() && !shader.expired());
    assert(queued.vs->code->program == 42);
    queued = Draw{};
    assert(image.expired() && buffer.expired() && shader.expired());
}
