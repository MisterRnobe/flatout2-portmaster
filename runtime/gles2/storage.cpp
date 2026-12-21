#include "storage.h"
#include <limits>
#include <vector>

namespace fo2render::gles2 {
BufferStorage::~BufferStorage() {
    glDeleteBuffers(1, &name_);
}

bool BufferStorage::upload(GLenum target, const void* data, size_t bytes, bool streamed) {
    if ((target != GL_ARRAY_BUFFER && target != GL_ELEMENT_ARRAY_BUFFER) ||
        !data || !bytes || bytes > size_t(std::numeric_limits<GLsizeiptr>::max()))
        return false;
    if (!name_) glGenBuffers(1, &name_);
    if (!name_) return false;
    glBindBuffer(target, name_);
    glBufferData(target, GLsizeiptr(bytes), data, streamed ? GL_STREAM_DRAW : GL_STATIC_DRAW);
    return glGetError() == GL_NO_ERROR;
}

TextureStorage::~TextureStorage() {
    glDeleteTextures(1, &name_);
}

bool TextureStorage::allocate(const RenderLimits& limits, uint32_t width, uint32_t height) {
    if (name_ || !limits.fitsTexture(width, height) || uint64_t(width)*height*4 > limits.textureBudgetBytes)
        return false;

    glGenTextures(1, &name_);
    if (!name_) return false;
    glBindTexture(GL_TEXTURE_2D, name_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    if (glGetError() != GL_NO_ERROR) {
        glDeleteTextures(1, &name_);
        name_ = 0;
        return false;
    }
    width_ = width;
    height_ = height;
    return true;
}

bool TextureStorage::upload(const PixelUpload& payload) {
    if (!name_ || payload.rowBytes != width_*4 || payload.rows != height_) return false;
    const auto row = width_*4;
    const size_t size = size_t(row)*height_;
    if (!payload.pixels || payload.pitch < row ||
        payload.bytes < uint64_t(height_-1)*payload.pitch + row)
        return false;
    const void* pixels = payload.pixels;
    std::vector<uint8_t> packed;
    if (payload.pitch != row) {
        packed.resize(size);
        payload.copyTo(packed.data(), packed.size(), row, height_);
        pixels = packed.data();
    }
    GLint alignment = 0;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, name_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
    return glGetError() == GL_NO_ERROR;
}
}
