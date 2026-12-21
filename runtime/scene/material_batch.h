#pragma once
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace fo2scene {
// Sorted material buckets 6 and 19 visit the same objects twice.
enum class MaterialTraversal : uint8_t { Ordinary, Reverse, Forward };

// Set by the producer from the current group or active effect.
enum class GroupProgram : uint32_t {
    Unknown, Modulate, ShadowProjection, Static2x, Sheared, Glass, Diffuse, Specular, Lamp, Directional,
    DefaultStatic, Color, Masked, Flare, Visibility, AlphaVisibility, Filter,
    ShadowMask, DriverMask, Window, FadedPaint, Driver, Scaled, Tinted2x, LitWindow, Texture, Water,
    PostLuma, PostRemap, PostCopy, PostThreshold, PostBox, PostCombine, PostMask, PostHighpass
};
constexpr unsigned postStride(GroupProgram p) {
    using G=GroupProgram;
    switch (p) {
        case G::PostLuma: case G::PostRemap: case G::PostCopy: case G::PostThreshold: return 24;
        case G::PostBox: case G::PostCombine: case G::PostMask: case G::PostHighpass: return 48;
        default: return 0;
    }
}

// DefaultStatic also covers orthographic overlays. Final selection uses
// the ordered clip matrix, so capture its defaults before either route.
inline bool spriteCandidate(GroupProgram p) {
    return p==GroupProgram::Static2x || p==GroupProgram::Tinted2x ||
           p==GroupProgram::Modulate || p==GroupProgram::DefaultStatic;
}

struct MaterialRoutes {
    bool sprites,lit,glass,shadows;
    bool overlays=false;
    bool accepts(unsigned stride) const {
        return (overlays && (stride==24 || stride==28 || stride==32 || stride==36 || stride==40)) ||
               (stride==12 && shadows) || (stride==20 && lit) || (stride==24 && (sprites || shadows)) ||
               (stride==32 && (lit || glass)) || (stride==36 && (glass || lit || shadows));
    }
};
inline const MaterialRoutes& materialRoutes() {
    auto enabled=[](const char* key) {
        auto flag=std::getenv(key);
        return !flag || std::strcmp(flag,"0");
    };
    static const MaterialRoutes routes{
        enabled("FO2_SCENE_SPRITES") && enabled("FO2_SCENE_DIRECT_SPRITES"),
        enabled("FO2_SCENE_LIT_MATERIALS"),enabled("FO2_SCENE_DIRECT_GLASS"),
        enabled("FO2_SCENE_CAR_SHADOWS"),enabled("FO2_SCENE_HUD")};
    return routes;
}

// All bindings and buffer uploads precede this command on the same FIFO.
// The range contains no pointers to mutable guest memory.
struct MaterialBatch {
    uint32_t indexed,strip,start,triangles;
    int32_t base;
    uint32_t minimum,vertices;
    GroupProgram program=GroupProgram::Unknown;
    uint32_t count() const { return strip ? triangles+2 : triangles*3; }
};
inline bool materialBatch(bool indexed,uint32_t topology,uint32_t start,uint32_t triangles,
                          int32_t base,uint32_t minimum,uint32_t vertices,MaterialBatch& out) {
    if ((topology!=4 && topology!=5) || !triangles || triangles>UINT32_MAX/3) return false;
    MaterialBatch batch{indexed,topology==5,start,triangles,indexed ? base : 0,
                        indexed ? minimum : 0,indexed ? vertices : 0};
    if (start>UINT32_MAX-batch.count()) return false;
    out=batch;
    return true;
}
}
