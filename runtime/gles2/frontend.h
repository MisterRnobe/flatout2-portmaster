#pragma once
#include "storage.h"
#include "../render/scene_packet.h"
#include "../scene/frontend.h"
#include <unordered_map>

namespace fo2scene { struct Resource; }

namespace fo2render::gles2 {
GLuint compile(GLenum stage, const char* source);

class Frontend {
    struct Entry {
        TextureStorage texture;
        std::weak_ptr<Image> owner;
        uint64_t version = 0, touched = 0;
        size_t bytes = 0;
        unsigned shift = 0;
        bool mipmapped = false;
        // ES2 sampler parameters belong to the texture, not the texture unit.
        GLenum minFilter = 0, magFilter = 0, wrapS = 0, wrapT = 0;
        float anisotropy = 0;
    };
    std::unordered_map<Image*,Entry> cache;
    uint64_t serial = 0;
    size_t resident = 0;
    struct Program {
        GLuint name = 0;
        GLint matrix, offset, mode, alpha, flip, spriteTint;
#ifdef FO2_SHADER_STAGES
        int stage=0;
        GLint sunDir=-1, ambient=-1, sun=-1;
#endif
        int lastMode = -1;
        std::array<float,16> lastClip{};
        bool clipValid = false;
    } plainProgram, testedProgram, simpleProgram;
    Program surfaceProgram, cutoutProgram, terrainProgram, leafProgram;
    Program maskedGeneric, maskedLeaf;
    float anisotropy = 1;
#ifdef FO2_DISCARD_SPLIT
    Program uncheckedGeneric, uncheckedCutout, uncheckedLeaf;
    Program& discardVariant(Program&,bool,bool);
#endif
    bool use(Program&);
    void setTransform(Program&, int, const float*);
    struct DriverSavings {
        unsigned uniforms = 0, attributes = 0, buffers = 0, sampler = 0;
    } skipped;
    struct Geometry {
        BufferStorage buffer;
        std::weak_ptr<const fo2scene::Resource> owner;
        uint64_t revision = 0, touched = 0;
        size_t bytes = 0;
    };
    std::unordered_map<const fo2scene::Resource*, Geometry> geometry;
    size_t geometryBytes = 0, budget = 16u << 20;
    struct GeometryStats {
        unsigned hits = 0, uploads = 0, expired = 0, revised = 0, evicted = 0;
        size_t uploaded = 0, streamed = 0;
    } stats, lastStats;
    bool bindStatic(GLenum, GLuint&, const std::shared_ptr<const fo2scene::Resource>&);
    BufferStorage vertices, indices;
    std::vector<uint16_t> rebased;
    unsigned uploads = 0, evictions = 0, sprites = 0, raceFrames = 0;
    size_t uploadedBytes = 0;
    bool skyDrawn = false;
    bool bind(const Draw&, unsigned slot, const RenderLimits&, GLuint);
public:
    ~Frontend();
    void resetGeometryCache(unsigned mib) {
        geometry.clear();
        geometryBytes=0;
        budget=size_t(mib)<<20;
    }
    const auto& lastGeometry() const { return lastStats; }
    size_t residentGeometry() const { return geometryBytes; }
    void endFrame();
    bool meshes(const MeshPacket&, const RenderLimits&, bool onscreen = true);
    bool draw(const Draw&, fo2scene::FrontendPass, const float* clip, const RenderLimits&, std::array<GLuint,2> sampled = {});
};
}
