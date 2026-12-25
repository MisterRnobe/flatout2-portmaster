#pragma once

#include "../render/capabilities.h"
#include "../render/row_upload.h"
#include <OpenGLES/ES2/gl.h>

namespace fo2render::gles2 {

// Create, update and release these objects on the ordered render consumer.
class BufferStorage {
    GLuint name_ = 0;
    size_t offset_ = 0;
public:
    BufferStorage() = default;
    BufferStorage(const BufferStorage&) = delete;
    BufferStorage& operator=(const BufferStorage&) = delete;
    ~BufferStorage();
    size_t offset() const { return offset_; }
    bool upload(GLenum target, const void* data, size_t bytes, bool streamed);
    GLuint name() const { return name_; }
};

class TextureStorage {
    GLuint name_ = 0;
    uint32_t width_ = 0, height_ = 0;
public:
    TextureStorage() = default;
    TextureStorage(const TextureStorage&) = delete;
    TextureStorage& operator=(const TextureStorage&) = delete;
    ~TextureStorage();
    // RGBA8 level zero, with GLES2-compatible sampling for NPOT textures.
    bool allocate(const RenderLimits&, uint32_t width, uint32_t height);
    bool upload(const PixelUpload&);
    GLuint name() const { return name_; }
};

}
