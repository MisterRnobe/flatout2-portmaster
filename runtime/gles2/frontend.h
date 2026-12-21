#pragma once
#include "storage.h"
#include "../render/scene_packet.h"
#include "../scene/frontend.h"
#include <unordered_map>

namespace fo2render::gles2 {
GLuint compile(GLenum stage, const char* source);

class Frontend {
    struct Entry {
        TextureStorage texture;
        std::weak_ptr<Image> owner;
        uint64_t version = 0, touched = 0;
        size_t bytes = 0;
        bool mipmapped = false;
    };
    std::unordered_map<Image*,Entry> cache;
    uint64_t serial = 0;
    size_t resident = 0;
    GLuint program = 0;
    GLint matrix, offset, mode, alpha, flip;
    BufferStorage vertices, indices;
    std::vector<uint16_t> rebased;
    bool initialize();
    bool bind(const Draw&, unsigned slot, const RenderLimits&, GLuint);
public:
    ~Frontend();
    bool meshes(const MeshPacket&, const RenderLimits&);
    bool draw(const Draw&, fo2scene::FrontendPass, const float* clip, const RenderLimits&, std::array<GLuint,2> sampled = {});
};
}
