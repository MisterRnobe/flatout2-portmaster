#include "../host/scene_repeat.h"
#include "sky.h"
#include "frontend.h"
#include "blend_mask.h"
#include "raster_probe.h"
#include "backend_probe.h"
#include "../render/dxt_decode.h"
#include "../scene/prepared_geometry.h"
#include <cstdio>
#include <string>

#ifdef FO2_BAKED_REPLAY
#include "baked_gl.h"
#endif

namespace fo2render::gles2 {
GLuint compile(GLenum stage, const char* source) {
    const GLuint shader = glCreateShader(stage);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok) return shader;
    GLchar log[512]{};
    glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
    std::fprintf(stderr, "[FO2 GLES2] Presentation shader: %s\n", log);
    glDeleteShader(shader);
    return 0;
}

namespace {
constexpr char vertex[] = R"(
attribute vec3 position;
attribute vec4 color;
attribute vec2 uv;
attribute vec2 maskUV;
uniform vec4 clip[4];
uniform vec2 pixel;
uniform vec2 flip;
uniform vec4 spriteTint;
varying mediump vec4 tint;
varying mediump vec4 coords;
void main() {
    vec4 p = vec4(position,1.0);
    vec4 q = vec4(dot(p,clip[0]),dot(p,clip[1]),dot(p,clip[2]),dot(p,clip[3]));
    q.xy += pixel*q.w;
    q.z = 2.0*q.z - q.w;
    gl_Position = q;
    tint = color.bgra * spriteTint;
    coords = vec4(uv,maskUV);
    coords.yw = mix(coords.yw,1.0-coords.yw,flip);
}
)";
// World meshes have no pixel offset, UV flip or vertex tint. Use separate
// vec2 varyings so both terrain reads use unmodified interpolated UVs.
constexpr char worldVertex[] = R"(
attribute vec3 position;
attribute vec2 uv;
uniform vec4 clip[4];
varying mediump vec2 baseUV;
#ifdef STAGE_LIGHT
attribute vec4 color;
uniform vec4 sunDir,ambient,sun;
varying mediump vec4 shade;
#endif
#ifdef DETAIL
attribute vec2 maskUV;
varying mediump vec2 detailUV;
#endif
void main() {
    vec4 p = vec4(position,1.0);
    vec4 q = vec4(dot(p,clip[0]),dot(p,clip[1]),dot(p,clip[2]),dot(p,clip[3]));
    q.z = 2.0*q.z - q.w;
    gl_Position = q;
    baseUV = uv;
#ifdef STAGE_LIGHT
    float diffuse = max(dot(color.xyz,sunDir.xyz),0.0);
    shade = vec4(clamp(ambient.rgb+sun.rgb*diffuse,0.0,1.4),
                 0.65*clamp((q.w-45.0)/180.0,0.0,1.0));
#endif
#ifdef DETAIL
    detailUV = maskUV;
#endif
}
)";
constexpr char worldFragment[] = R"(
precision mediump float;
uniform sampler2D atlas;
varying mediump vec2 baseUV;
#ifdef STAGE_LIGHT
varying mediump vec4 shade;
#endif
#ifdef DETAIL
uniform sampler2D mask;
varying mediump vec2 detailUV;
#endif
void main() {
    vec4 c = texture2D(atlas,baseUV);
#ifdef CUTOUT
    if (c.a < 0.5) discard;
#endif
#ifdef DETAIL
    c = vec4(c.rgb*texture2D(mask,detailUV).rgb,1.0);
#endif
#ifdef STAGE_LIGHT
    c.rgb=mix(c.rgb*shade.rgb,vec3(0.72,0.79,0.84),shade.a);
#endif
    gl_FragColor = c;
}
)";
constexpr char leafFragment[] = R"(
precision mediump float;
varying mediump vec4 tint;
varying mediump vec4 coords;
uniform sampler2D atlas;
void main() {
    vec4 c = texture2D(atlas,coords.xy)*tint;
#ifdef BLENDED_MASK
    c *= step(0.5,c.a);
#else
    if (c.a < 0.5) discard;
#endif
    gl_FragColor = c;
}
)";
constexpr char fragment[] = R"(
precision mediump float;
varying mediump vec4 tint;
varying mediump vec4 coords;
uniform sampler2D atlas;
uniform sampler2D mask;
uniform int mode;
#ifdef ALPHA_TEST
uniform vec2 alphaTest;
#endif
void main() {
    vec4 c = tint;
    if (mode != 0) {
        vec4 texel = texture2D(atlas,coords.xy);
        if (mode == 1) c *= texel;
        if (mode == 2) c = vec4(texel.rgb,texel.a*texture2D(mask,coords.zw).a);
        if (mode == 4) c = vec4(texel.rgb*texture2D(mask,coords.zw).rgb,1.0);
        if (mode == 3) c = vec4(texel.rgb*texture2D(mask,coords.xy).rgb,texel.a*tint.a);
    }
#ifdef ALPHA_TEST
    float op = alphaTest.x;
    float a = floor(c.a*255.0+0.5);
    float ref = floor(alphaTest.y*255.0+0.5);
    if (op == 1.0 || (op == 2.0 && a >= ref) || (op == 3.0 && a != ref) ||
        (op == 4.0 && a > ref) || (op == 5.0 && a <= ref) ||
        (op == 6.0 && a == ref) || (op == 7.0 && a < ref)) {
#ifdef BLENDED_MASK
        c = vec4(0.0);
#else
        discard;
#endif
    }
#endif
    gl_FragColor = c;
}
)";

GLenum wrap(AddressMode address, bool pot) {
    if (pot && address == AddressMode::Repeat) return GL_REPEAT;
    if (pot && address == AddressMode::MirrorRepeat) return GL_MIRRORED_REPEAT;
    return GL_CLAMP_TO_EDGE;
}

bool raster(const Draw& draw) {
    const auto& r = draw.raster;
    const auto* v = r.viewport;
    if (!v[2] || !v[3] || r.stencilOn) return false;
    const GLint height = draw.color->height;
    glViewport(v[0],height-v[1]-v[3],v[2],v[3]);
    glDepthRangef(v[4],v[5]);
    if (RasterProbe::active && RasterProbe::active->pixel) {
        const GLint x=draw.color->width/2,y=height/2;
        const auto* s=r.scissor;
        const int top=height-1-y;
        const bool inside=!r.scissorOn || (x>=GLint(s[0]) && x-GLint(s[0])<GLint(s[2]) &&
            top>=GLint(s[1]) && top-GLint(s[1])<GLint(s[3]));
        glEnable(GL_SCISSOR_TEST);
        glScissor(x,y,inside?1:0,inside?1:0);
    } else if (r.scissorOn) {
        const auto* s = r.scissor;
        glEnable(GL_SCISSOR_TEST);
        glScissor(s[0],height-GLint(s[1])-GLint(s[3]),s[2],s[3]);
    } else glDisable(GL_SCISSOR_TEST);
    if (r.depthOn && draw.depth) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_NEVER+unsigned(r.depthCompare));
    } else glDisable(GL_DEPTH_TEST);
    glDepthMask(r.depthWrite);
    if (r.cull == CullMode::None) glDisable(GL_CULL_FACE);
    else {
        glEnable(GL_CULL_FACE);
        glFrontFace(GL_CW);
        glCullFace(r.cull == CullMode::Back ? GL_BACK : GL_FRONT);
    }
    glColorMask(r.colorMask&1,(r.colorMask>>1)&1,(r.colorMask>>2)&1,(r.colorMask>>3)&1);
#ifdef FO2_SHADER_STAGES
    if (BackendProbe::stage==BackendProbe::Single || BackendProbe::stage==BackendProbe::NoBlend) glDisable(GL_BLEND);
    else
#endif
    if (r.blendOn) {
        constexpr GLenum factors[] = {GL_ZERO,GL_ONE,GL_SRC_COLOR,GL_ONE_MINUS_SRC_COLOR,
            GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA,
            GL_DST_COLOR,GL_ONE_MINUS_DST_COLOR,GL_SRC_ALPHA_SATURATE,GL_CONSTANT_COLOR,GL_ONE_MINUS_CONSTANT_COLOR};
        constexpr GLenum equations[] = {GL_FUNC_ADD,GL_FUNC_SUBTRACT,GL_FUNC_REVERSE_SUBTRACT};
        if (r.blend > BlendOp::ReverseSubtract || r.blendAlpha > BlendOp::ReverseSubtract) return false;
        glEnable(GL_BLEND);
        glBlendColor(r.blendColor[0],r.blendColor[1],r.blendColor[2],r.blendColor[3]);
        glBlendEquationSeparate(equations[unsigned(r.blend)],equations[unsigned(r.blendAlpha)]);
        glBlendFuncSeparate(factors[unsigned(r.src)],factors[unsigned(r.dst)],
                            factors[unsigned(r.srcAlpha)],factors[unsigned(r.dstAlpha)]);
    } else glDisable(GL_BLEND);
    return true;
}
}

Frontend::~Frontend() {
    glDeleteProgram(plainProgram.name);
    glDeleteProgram(testedProgram.name);
    glDeleteProgram(simpleProgram.name);
    glDeleteProgram(surfaceProgram.name);
    glDeleteProgram(cutoutProgram.name);
    glDeleteProgram(terrainProgram.name);
    glDeleteProgram(leafProgram.name);
    glDeleteProgram(maskedGeneric.name);
    glDeleteProgram(maskedLeaf.name);
#ifdef FO2_DISCARD_SPLIT
    glDeleteProgram(uncheckedGeneric.name);
    glDeleteProgram(uncheckedCutout.name);
    glDeleteProgram(uncheckedLeaf.name);
#endif
}

#ifdef FO2_DISCARD_SPLIT
// Keep both programs alive. A single recorded frame can mix the two.
Frontend::Program& Frontend::discardVariant(Program& p,bool screen,bool plant) {
    using B=BackendProbe;
    const auto group=screen ? B::HUDDiscard : plant ? B::PlantDiscard : B::OtherDiscard;
    if (B::stage!=group && B::stage!=B::NoTest) return p;
    if (&p==&testedProgram) return uncheckedGeneric;
    if (&p==&cutoutProgram) return uncheckedCutout;
    if (&p==&leafProgram) return uncheckedLeaf;
    return p;
}
#endif

bool Frontend::use(Program& shader) {
#ifdef FO2_SHADER_STAGES
    if (shader.stage!=BackendProbe::stage) {
        glDeleteProgram(shader.name);
        shader=Program{};
        shader.stage=BackendProbe::stage;
    }
#endif
    auto& program = shader.name;
    if (program) {
        glUseProgram(program);
        return true;
    }
    auto* layout=&shader;
#ifdef FO2_DISCARD_SPLIT
    if (layout==&uncheckedGeneric) layout=&testedProgram;
    if (layout==&uncheckedCutout) layout=&cutoutProgram;
    if (layout==&uncheckedLeaf) layout=&leafProgram;
#endif
    const bool tested = layout == &testedProgram || layout == &maskedGeneric;
    // With no varying inputs the linker also removes unused vertex outputs.
    std::string source = layout==&simpleProgram ?
        "precision mediump float; void main(){ gl_FragColor=vec4(0.5,0.5,0.5,1.0); }" : tested ? std::string("#define ALPHA_TEST 1\n") + fragment : fragment;
    std::string vsSource=vertex;
    if (layout==&surfaceProgram || layout==&cutoutProgram || layout==&terrainProgram) {
        const std::string defs=layout==&terrainProgram ? "#define DETAIL 1\n" :
                               layout==&cutoutProgram ? "#define CUTOUT 1\n" : "";
        vsSource=defs+worldVertex;
        source=defs+worldFragment;
    } else if (layout==&leafProgram || layout==&maskedLeaf) source=leafFragment;
    if (layout==&maskedGeneric || layout==&maskedLeaf)
        source="#define BLENDED_MASK 1\n"+source;
#ifdef FO2_SHADER_STAGES
#ifdef FO2_EFFECT_SPLIT
#ifdef FO2_DISCARD_SPLIT
    if (layout!=&shader) {
#else
    if (BackendProbe::stage==BackendProbe::NoTest) {
#endif
        // Keep texture, tint and blending intact in every fragment program.
        for (auto pos=source.find("discard;");pos!=std::string::npos;pos=source.find("discard;"))
            source.replace(pos,8,"{}");
    }
#endif
    if (BackendProbe::stage==BackendProbe::Single) {
        // Keep vertex tint and geometry but remove alpha testing and mask reads.
        if (layout==&leafProgram || layout==&testedProgram || layout==&plainProgram)
            source=R"(precision mediump float;
                varying mediump vec4 tint;
                varying mediump vec4 coords;
                uniform sampler2D atlas;
                uniform int mode;
                void main() {
                    vec4 c=tint;
                    if (mode!=0) c*=texture2D(atlas,coords.xy);
                    gl_FragColor=vec4(c.rgb,1.0);
                })";
        if (layout==&cutoutProgram) source=worldFragment;
    }
    if (BackendProbe::lit() && (layout==&surfaceProgram || layout==&cutoutProgram ||
                                layout==&terrainProgram)) {
        vsSource="#define STAGE_LIGHT 1\n"+vsSource;
        source="#define STAGE_LIGHT 1\n"+source;
    }
#endif
    const GLuint vs = compile(GL_VERTEX_SHADER,vsSource.c_str());
    const GLuint fs = compile(GL_FRAGMENT_SHADER,source.c_str());
    if (vs && fs) {
        program = glCreateProgram();
        glAttachShader(program,vs);
        glAttachShader(program,fs);
        glBindAttribLocation(program,0,"position");
        glBindAttribLocation(program,1,"color");
        glBindAttribLocation(program,2,"uv");
        glBindAttribLocation(program,3,"maskUV");
        glLinkProgram(program);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (!program) return false;
    GLint linked = 0;
    glGetProgramiv(program,GL_LINK_STATUS,&linked);
    if (!linked) {
        char log[512]{};
        glGetProgramInfoLog(program,sizeof(log),nullptr,log);
        std::fprintf(stderr,"[FO2 GLES2] %s program: %s\n",tested ? "alpha test" : "plain",log);
        glDeleteProgram(program);
        program = 0;
        return false;
    }
    glUseProgram(program);
#ifdef FO2_SHADER_STAGES
    shader.sunDir=glGetUniformLocation(program,"sunDir");
    shader.ambient=glGetUniformLocation(program,"ambient");
    shader.sun=glGetUniformLocation(program,"sun");
#endif
    shader.spriteTint = glGetUniformLocation(program,"spriteTint");
    const auto* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    if (ext && std::strstr(ext,"GL_EXT_texture_filter_anisotropic")) {
        GLfloat limit=1;
        glGetFloatv(0x84FF,&limit); // GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
        anisotropy=std::min(4.f,limit);
    }
    glUniform1i(glGetUniformLocation(program,"atlas"),0);
    glUniform1i(glGetUniformLocation(program,"mask"),1);
    shader.matrix = glGetUniformLocation(program,"clip[0]");
    shader.offset = glGetUniformLocation(program,"pixel");
    shader.flip = glGetUniformLocation(program,"flip");
    shader.mode = glGetUniformLocation(program,"mode");
    shader.alpha = glGetUniformLocation(program,"alphaTest");
    return true;
}

bool Frontend::bind(const Draw& draw, unsigned slot, const RenderLimits& limits, GLuint rendered) {
    if (rendered) {
        glActiveTexture(GL_TEXTURE0+slot);
        glBindTexture(GL_TEXTURE_2D,rendered);
        const auto& sampler = draw.samplers[slot];
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,sampler.minLinear ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,sampler.magLinear ? GL_LINEAR : GL_NEAREST);
        return true;
    }
    // prepareFrontend permits an empty atlas only for an orthographic fade.
    static const auto black = [] {
        auto pixel = std::make_shared<Image>();
        pixel->rgba = {{0,0,0,255}};
        return pixel;
    }();
    const auto& image = draw.textures[slot] ? draw.textures[slot] : black;
    if (!image || image->faces != 1 || image->rgba.empty() || (!image->blocks && image->rgba[0].empty())) return false;
    // Use the next authored mip for large atlases. The guest still sees
    // the original dimensions and texture coordinates stay normalized.
    const unsigned extent = std::max(image->width,image->height);
    unsigned shift = extent > 1024 ? 1 : 0;
    if (skyDrawn) {
        const unsigned cap = draw.streamKind==Draw::StreamKind::Sprites ? 256u : 512u;
        while ((extent>>shift)>cap) ++shift;
    }
    glActiveTexture(GL_TEXTURE0+slot);
    auto found = cache.find(image.get());
    if (found != cache.end() && found->second.owner.expired()) {
        resident -= found->second.bytes;
        cache.erase(found);
    }
    auto& entry = cache[image.get()];
    entry.touched = serial;
    // Keep the storage dimensions stable when a second material shares the image.
    if (entry.texture.name()) shift=entry.shift;
    else entry.shift=shift;
    // Some guest uploads arrive as a single decoded level. Use an authored
    // level when present, otherwise downsample the full image once on upload.
    const bool authored = shift<image->levels && shift<image->rgba.size() &&
        (!image->rgba[shift].empty() ||
         (image->blocks && shift<image->blocks->size() && !image->blocks->at(shift).empty()));
    const unsigned first = authored ? shift : 0;
    const auto w = std::max(1u,image->width >> shift), h = std::max(1u,image->height >> shift);
    const auto levels = shift != first ? 1u : image->levels - first;
    const bool pot = !(w&(w-1)) && !(h&(h-1));
    if (!entry.texture.name()) {
        size_t charge = size_t(w)*h*4;
        if (pot) for (unsigned i=1; i<levels; ++i)
            charge += size_t(std::max(1u,w>>i))*std::max(1u,h>>i)*4;
        while (resident+charge > std::min(limits.textureBudgetBytes,36u<<20)) {
            auto oldest = cache.end();
            for (auto it=cache.begin(); it!=cache.end(); ++it) {
                if (it->second.touched == serial) continue;
                if (oldest == cache.end() || it->second.touched < oldest->second.touched) oldest = it;
            }
            if (oldest == cache.end()) return false;
            ++evictions;
            resident -= oldest->second.bytes;
            cache.erase(oldest);
        }
        if (!entry.texture.allocate(limits,w,h)) return false;
        entry.owner = image;
        entry.bytes = charge;
        resident += charge;
    }
    glBindTexture(GL_TEXTURE_2D,entry.texture.name());
    if (entry.version != image->version) {
        Bytes scratch;
        auto pixelsAt = [&](unsigned i) -> const Bytes& {
            const auto& rgba = image->rgba.at(first+i);
            if (!rgba.empty() || !image->blocks) return rgba;
            const auto& raw = image->blocks->at(first+i);
            const auto mode = image->blockFormat == BlockFormat::BC1 ? 1 :
                              image->blockFormat == BlockFormat::BC2 ? 3 : 5;
            Bytes().swap(scratch);
            scratch = decodeDXT(mode,std::max(1u,image->width>>(first+i)),
                                std::max(1u,image->height>>(first+i)),raw.data(),raw.size());
            return scratch;
        };
        const auto& base = pixelsAt(0);
        Bytes reduced;
        if (shift != first) {
            if (base.size()!=size_t(image->width)*image->height*4) return false;
            reduced.resize(size_t(w)*h*4);
            for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
                const unsigned dx=std::min(image->width,1u<<shift);
                const unsigned dy=std::min(image->height,1u<<shift);
                unsigned sum[4]={};
                for (unsigned j=0;j<dy;++j) {
                    const auto* row=base.data()+(size_t(y*dy+j)*image->width+x*dx)*4;
                    for (unsigned i=0;i<dx;++i) for (unsigned c=0;c<4;++c)
                        sum[c]+=row[i*4+c];
                }
                for (unsigned c=0;c<4;++c)
                    reduced[(size_t(y)*w+x)*4+c]=(sum[c]+dx*dy/2)/(dx*dy);
            }
        }
        const auto& upload = reduced.empty() ? base : reduced;
        if (!entry.texture.upload({upload.data(),upload.size(),w*4,h,w*4})) return false;
        entry.mipmapped = false;
        if (pot) for (unsigned i=1; i<levels; ++i) {
            const auto mw = std::max(1u,w>>i), mh = std::max(1u,h>>i);
            const auto& pixels = pixelsAt(i);
            if (pixels.size() != size_t(mw)*mh*4) break;
            glTexImage2D(GL_TEXTURE_2D,i,GL_RGBA,mw,mh,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
            if (mw == 1 && mh == 1) entry.mipmapped = true;
        }
        if (glGetError() != GL_NO_ERROR) return false;
        if (skyDrawn && !raceFrames && entry.bytes>=(512u<<10))
            std::printf("[FO2 GLES2] texture=%ux%u stored=%ux%u levels=%u shadow=%d sprite=%d\n",
                        image->width,image->height,w,h,levels,int(bool(image->blocks)),
                        int(draw.streamKind==Draw::StreamKind::Sprites));
        ++uploads;
        uploadedBytes += entry.bytes;
        entry.version = image->version;
    }
    const auto& sampler = draw.samplers[slot];
    GLenum min = sampler.minLinear ? GL_LINEAR : GL_NEAREST;
    if (sampler.mipEnabled && entry.mipmapped) {
        if (sampler.mipLinear) min = sampler.minLinear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR;
        else min = sampler.minLinear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST;
    }
    const auto parameter = [&](GLenum key, GLenum value, GLenum& previous) {
        if (previous == value) { ++skipped.sampler; return; }
        glTexParameteri(GL_TEXTURE_2D,key,value);
        previous = value;
    };
    if (anisotropy>1) {
        const float amount = std::min(anisotropy,std::max(1.f,sampler.maxAnisotropy));
        if (entry.anisotropy != amount) {
            glTexParameterf(GL_TEXTURE_2D,0x84FE,amount);
            entry.anisotropy = amount;
        } else ++skipped.sampler;
    }
    parameter(GL_TEXTURE_MIN_FILTER,min,entry.minFilter);
    parameter(GL_TEXTURE_MAG_FILTER,sampler.magLinear ? GL_LINEAR : GL_NEAREST,entry.magFilter);
    parameter(GL_TEXTURE_WRAP_S,wrap(sampler.address[0],pot),entry.wrapS);
    parameter(GL_TEXTURE_WRAP_T,wrap(sampler.address[1],pot),entry.wrapT);
    return true;
}

// World, camera and projection use the column layout of the native scene.
// The shader consumes rows, then remaps guest Z from [0,w] to [-w,w].
static fo2scene::Matrix clipRows(const fo2scene::Submission& scene, const fo2scene::Matrix& world) {
    fo2scene::Matrix clip{};
    const auto& camera = scene.camera;
    const auto& projection = scene.projection;
    for (unsigned col=0; col<4; ++col) {
        float view[4] = {0,0,0,col==3 ? 1.f : 0.f};
        for (unsigned axis=0; axis<3; ++axis)
            for (unsigned k=0; k<3; ++k)
                view[axis] += camera[4*axis+k]*(world[4*col+k]-camera[12+k]*view[3]);
        view[2] *= projection[11];
        for (unsigned row=0; row<4; ++row)
            for (unsigned k=0; k<4; ++k)
                clip[4*row+col] += projection[4*k+row]*view[k];
    }
    return clip;
}

// Only this frontend writes the uniforms of its private program. Switching
// to the presentation program leaves them intact.
void Frontend::setTransform(Program& shader, int kind, const float* rows) {
    if (kind != shader.lastMode) {
        if (shader.mode>=0) glUniform1i(shader.mode,kind);
        shader.lastMode = kind;
    } else ++skipped.uniforms;
    const auto bytes = shader.lastClip.size()*sizeof(float);
    if (!shader.clipValid || std::memcmp(shader.lastClip.data(),rows,bytes)) {
        glUniform4fv(shader.matrix,4,rows);
        std::memcpy(shader.lastClip.data(),rows,bytes);
        shader.clipValid = true;
    } else ++skipped.uniforms;
}

// Keep whole static snapshots so different submeshes can share an upload.
// Never pin the guest storage or evict a buffer bound by the current packet.
bool Frontend::bindStatic(GLenum target, GLuint& bound, const fo2scene::Snapshot& source) {
    if (!source || source->dynamic || source->bytes.size() > budget) return false;
    auto found = geometry.find(source.get());
    if (found != geometry.end()) {
        auto& entry = found->second;
        if (!entry.owner.expired() && entry.revision == source->revision) {
            ++stats.hits;
            if (bound != entry.buffer.name()) {
                bound = entry.buffer.name();
                glBindBuffer(target,bound);
            } else ++skipped.buffers;
            entry.touched = serial;
            return true;
        }
        if (entry.owner.expired()) ++stats.expired;
        else ++stats.revised;
        geometryBytes -= entry.bytes;
        geometry.erase(found);
    }
    const size_t size = source->bytes.size();
    while (geometryBytes + size > budget) {
        auto oldest = geometry.end();
        for (auto it=geometry.begin(); it!=geometry.end(); ++it) {
            if (it->second.touched == serial) continue;
            if (it->second.owner.expired()) { oldest = it; break; }
            if (oldest == geometry.end() || it->second.touched < oldest->second.touched) oldest = it;
        }
        if (oldest == geometry.end()) return false;
        if (oldest->second.owner.expired()) ++stats.expired;
        else ++stats.evicted;
        geometryBytes -= oldest->second.bytes;
        geometry.erase(oldest);
    }
    auto& entry = geometry[source.get()];
    if (!entry.buffer.upload(target,source->bytes.data(),size,false)) {
        bound = 0;
        geometry.erase(source.get());
        return false;
    }
    bound = entry.buffer.name();
    entry.owner = source;
    entry.revision = source->revision;
    entry.touched = serial;
    entry.bytes = size;
    ++stats.uploads;
    stats.uploaded += size;
    geometryBytes += size;
    return true;
}

void Frontend::endFrame() {
    if (skyDrawn && (++raceFrames<=5 || raceFrames%120==0)) {
        std::printf("[FO2 GLES2] scene=%u sprites=%u uploads=%u KiB=%zu evictions=%u residentKiB=%zu\n",
                    raceFrames,sprites,uploads,uploadedBytes>>10,evictions,resident>>10);
        std::printf("[FO2 GEOMETRY] scene=%u hits=%u uploads=%u staticKiB=%zu meshStreamKiB=%zu "
                    "expired=%u revised=%u evicted=%u residentKiB=%zu\n",
                    raceFrames,stats.hits,stats.uploads,stats.uploaded>>10,stats.streamed>>10,
                    stats.expired,stats.revised,stats.evicted,geometryBytes>>10);
        std::printf("[FO2 GL SKIP] scene=%u uniforms=%u attributes=%u buffers=%u sampler=%u\n",
                    raceFrames,skipped.uniforms,skipped.attributes,skipped.buffers,skipped.sampler);
    }
    skipped = {};
    lastStats = stats;
    stats = {};
    skyDrawn=false;
    sprites=uploads=evictions=0;
    uploadedBytes=0;
}

bool Frontend::meshes(const MeshPacket& packet, const RenderLimits& limits, bool onscreen) {
    const auto& scene = *packet.submission;

    Draw state;
    state.color = packet.pass.color;
    state.depth = packet.pass.depth;
    const auto& vp = packet.pass.viewport;
    state.raster.viewport[2] = float(vp.width);
    state.raster.viewport[3] = float(vp.height);
    state.raster.viewport[4] = vp.minDepth;
    state.raster.viewport[5] = vp.maxDepth;
    if (!raster(state)) return false;
    if (packet.pass.scissorOn) {
        const auto& s = packet.pass.scissor;
        glEnable(GL_SCISSOR_TEST);
        if (RasterProbe::active && RasterProbe::active->pixel) {
            const GLint x=state.color->width/2,y=state.color->height/2;
            const int top=int(vp.height)-1-y;
            const bool inside=x>=s.left && x<s.right && top>=s.top && top<s.bottom;
            glScissor(x,y,inside?1:0,inside?1:0);
        } else glScissor(s.left,int(vp.height)-s.bottom,std::max(0,s.right-s.left),std::max(0,s.bottom-s.top));
    }
    if (!skyDrawn && onscreen && scene.raceVisible.value_or(false) &&
        vp.width==state.color->width && vp.height==state.color->height) {
        skyDrawn=true;
        const auto faces=skies.current();
        if (faces[0]) {
            static const GLfloat corners[][5]={
                {-1,1,1,0,0},{-1,-1,1,0,2},{1,1,1,1,0},{1,-1,1,1,2},
                {1,1,1,0,0},{1,-1,1,0,2},{1,1,-1,1,0},{1,-1,-1,1,2},
                {1,1,-1,0,0},{1,-1,-1,0,2},{-1,1,-1,1,0},{-1,-1,-1,1,2},
                {-1,1,-1,0,0},{-1,-1,-1,0,2},{-1,1,1,1,0},{-1,-1,1,1,2},
                {-1,1,-1,0,0},{-1,1,1,0,1},{1,1,-1,1,0},{1,1,1,1,1}
            };
            auto world=fo2scene::identity;
            std::copy_n(scene.camera.begin()+12,3,world.begin()+12);
            auto rows=clipRows(scene,world);
            std::copy_n(rows.begin()+12,4,rows.begin()+8); // far plane
            auto& sky=BackendProbe::simple() ? simpleProgram : plainProgram;
            if (!use(sky)) return false;
            glUniform4f(sky.spriteTint,1,1,1,1);
            setTransform(sky,1,rows.data());
            glUniform2f(sky.offset,0,0);
            glUniform2f(sky.flip,0,0);
            glDepthMask(GL_FALSE);
            glDisableVertexAttribArray(1);
            glVertexAttrib4f(1,1,1,1,1);
            glDisableVertexAttribArray(3);
            glBindBuffer(GL_ARRAY_BUFFER,0);
            glEnableVertexAttribArray(0);
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof corners[0],corners);
            glVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,sizeof corners[0],&corners[0][3]);
            state.samplers[0].address[0]=state.samplers[0].address[1]=AddressMode::ClampToEdge;
            ++serial;
            for (unsigned i=0;i<5;++i) {
                state.textures[0]=faces[i];
                if (bind(state,0,limits,0)) {
                    if (RasterProbe::issue()) glDrawArrays(GL_TRIANGLE_STRIP,4*i,4);
                }
            }
            glDepthMask(GL_TRUE);
        }
    }
    const auto& material = scene.material;
    const bool tested = material.tree || material.cutout;
    state.textures[0] = scene.images.base;
    state.samplers[0].address[0] = state.samplers[0].address[1] = AddressMode::Repeat;
    state.samplers[0].mipEnabled = true;
    if (scene.images.detail) {
        state.samplers[0].address[0]=state.samplers[0].address[1]=AddressMode::ClampToEdge;
        state.samplers[0].mipLinear=true;
    }
    ++serial;
    const bool textured = state.textures[0] && bind(state,0,limits,0);
    state.textures[1] = scene.images.detail;
    state.samplers[1] = state.samplers[0];
    state.samplers[1].address[0]=state.samplers[1].address[1]=AddressMode::Repeat;
    state.samplers[1].maxAnisotropy=anisotropy;
#ifdef FO2_SHADER_STAGES
    if (BackendProbe::stage>=BackendProbe::Single && BackendProbe::stage<=BackendProbe::Light)
        state.textures[1].reset();
#endif
    const bool terrain = textured && state.textures[1] && bind(state,1,limits,0);
    // Mixed UV layouts still need per-item mode switches in the generic shader.
    const auto uniformUVs = [&] {
        // The FIFO visibility pass already checked the first UV set. A detail
        // texture also needs a second set, which that pass does not check.
        if (packet.prepared && !terrain) return packet.prepared->textured;
        return std::all_of(scene.items.begin(),scene.items.end(),[&](const auto& item) {
            const auto& m=item.mesh;
            return fo2scene::PreparedGeometry::validUV(m) && (!terrain || m.uvOffset+16<=m.stride);
        });
    };
    const bool specialized = BackendProbe::specialized() && textured && !(terrain && tested) && uniformUVs();
    auto& worldShader = specialized ? (terrain ? terrainProgram : tested ? cutoutProgram : surfaceProgram) :
                   BackendProbe::simple() ? simpleProgram : (tested ? testedProgram : plainProgram);
#ifdef FO2_DISCARD_SPLIT
    auto& shader=discardVariant(worldShader,false,material.tree);
#else
    auto& shader=worldShader;
#endif
    if (!use(shader)) return false;
#ifdef FO2_SHADER_STAGES
    const bool light=shader.sunDir>=0;
    const auto& env=scene.lighting;
    const bool directional=light && env.valid && !material.unlit && !scene.images.detail;
    if (light) {
        const auto& a=env.ambient;
        const auto& l=env.sun;
        glUniform4f(shader.ambient,directional?a[0]:1.f,directional?a[1]:1.f,directional?a[2]:1.f,1.f);
        glUniform4f(shader.sun,directional?l[0]:0.f,directional?l[1]:0.f,directional?l[2]:0.f,1.f);
    }
#endif
    if (!specialized) {
        glUniform4f(shader.spriteTint,1,1,1,1);
        glUniform2f(shader.offset,0,0);
        glUniform2f(shader.flip,0,0);
        if (tested) glUniform2f(shader.alpha,7.f,128.f/255.f);
    }
    glDisableVertexAttribArray(1);
    glVertexAttrib4f(1,1,1,1,1);
    glDisableVertexAttribArray(3);
    // Packet-local bindings cannot outlive a cache eviction or a sprite pass.
    GLuint boundVertex = 0, boundIndex = 0;
    int positionEnabled = -1, uvEnabled = -1, maskEnabled = 0;
    const auto attribute = [&](GLuint index, bool enabled, int& previous) {
        if (previous == enabled) { ++skipped.attributes; return; }
        if (enabled) glEnableVertexAttribArray(index);
        else glDisableVertexAttribArray(index);
        previous = enabled;
    };
    for (size_t i=0; i<scene.items.size(); ++i) {
        if (packet.prepared && i<packet.prepared->hidden.size() && packet.prepared->hidden[i]) continue;
        const auto& item = scene.items[i];
        const auto& m = item.mesh;
        const auto count = item.count();
        const bool cached = bindStatic(GL_ARRAY_BUFFER,boundVertex,item.vertex);
        const bool direct = cached && item.first() >= m.minimum &&
                            bindStatic(GL_ELEMENT_ARRAY_BUFFER,boundIndex,item.index);
        uintptr_t base = cached ? uintptr_t(item.first() - (direct ? m.minimum : 0))*m.stride : 0;
        if (direct) {
            if (!item.validForDraw()) return false;
        } else {
            if (!item.validRanges()) return false;
            const auto* src = item.indices().data()+size_t(m.start)*2;
            rebased.resize(count);
            for (unsigned j=0; j<count; ++j) {
                uint16_t index;
                std::memcpy(&index,src+size_t(j)*2,2);
                if (index<m.minimum || index-m.minimum>=m.vertices) return false;
                rebased[j] = uint16_t(index-m.minimum);
            }
            if (!cached) boundVertex = 0;
            boundIndex = 0;
            stats.streamed += size_t(count)*2 + (cached ? 0 : size_t(m.vertices)*m.stride);
            if ((!cached && !vertices.upload(GL_ARRAY_BUFFER,item.vertices().data()+size_t(item.first())*m.stride,
                                 size_t(m.vertices)*m.stride,true)) ||
                !indices.upload(GL_ELEMENT_ARRAY_BUFFER,rebased.data(),size_t(count)*2,true)) return false;
            if (!cached) base=vertices.offset();
        }
#ifdef FO2_SHADER_STAGES
        if (terrain) ++BackendProbe::detailDraws;
        if (light) {
            ++BackendProbe::fogged;
            if (directional) ++BackendProbe::directLight;
            // Float3 normal at byte 12 for UV offsets >=24, as in scene_live.inc.
            // Baked terrain keeps its own irradiance. Other layouts use world up.
            if (directional && m.uvOffset>=24 && m.stride>=24) {
                glEnableVertexAttribArray(1);
                glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,m.stride,reinterpret_cast<const void*>(base+12));
                auto axis=[&](int k) {
                    return m.world[k]*env.toSun[0]+m.world[k+1]*env.toSun[1]+m.world[k+2]*env.toSun[2];
                };
                glUniform4f(shader.sunDir,axis(0),axis(4),axis(8),0.f);
            } else {
                glDisableVertexAttribArray(1);
                glVertexAttrib4f(1,0.f,1.f,0.f,0.f);
                glUniform4f(shader.sunDir,0.f,directional?env.toSun[1]:0.f,0.f,0.f);
            }
        }
#endif
        attribute(0,true,positionEnabled);
        glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,m.stride,reinterpret_cast<const void*>(base));
        const bool uv = specialized || (textured && fo2scene::PreparedGeometry::validUV(m));
        attribute(2,uv,uvEnabled);
        if (uv) {
            glVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,m.stride,reinterpret_cast<const void*>(base+m.uvOffset));
        }
        const bool tiled = terrain && (specialized || (uv && m.uvOffset+16 <= m.stride));
        attribute(3,tiled,maskEnabled);
        if (tiled) {
            glVertexAttribPointer(3,2,GL_FLOAT,GL_FALSE,m.stride,reinterpret_cast<const void*>(base+m.uvOffset+8));
        }
        const auto transform = clipRows(scene,m.world);
        setTransform(shader,tiled ? 4 : uv ? 1 : 0,transform.data());
        if (fo2host::repeat::enabled()) {
            auto& stats=fo2host::repeat::render();
            if (direct) ++stats.direct;
            else ++stats.stream;
        }
#ifdef FO2_EFFECT_SPLIT
        if (auto* f=BakedFrame::recording)
            f->classify(tested,false,material.tree,false,false,
                        material.tree && BackendProbe::stage==BackendProbe::NoPlants);
#endif
        if (RasterProbe::issue()) glDrawElements(m.strip ? GL_TRIANGLE_STRIP : GL_TRIANGLES,count,GL_UNSIGNED_SHORT,
                       reinterpret_cast<const void*>(direct ? uintptr_t(m.start)*2 : indices.offset()));
    }
    glDisableVertexAttribArray(3);
    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(2);
    return glGetError()==GL_NO_ERROR;
}

bool Frontend::draw(const Draw& draw, fo2scene::FrontendPass pass, const float* clip, const RenderLimits& limits, std::array<GLuint,2> sampled) {
    using Pass = fo2scene::FrontendPass;
    GLint kind;
    switch (pass) {
    case Pass::Color: kind = 0; break;
    case Pass::Modulate: kind = 1; break;
    case Pass::Masked: kind = 2; break;
    case Pass::Flare: kind = 3; break;
    default: return false;
    }
    const float op = draw.effects[0] ? draw.effects[1] : 0;
    const bool tested = op >= 1 && op <= 7;
    const bool leaf=BackendProbe::specialized() && draw.streamKind==Draw::StreamKind::Sprites &&
                    kind==1 && op==7 && std::abs(draw.effects[2]*255.f-128.f)<0.49f;
    auto& spriteShader = leaf ? leafProgram : BackendProbe::simple() ? simpleProgram :
                   (tested ? testedProgram : plainProgram);
#ifdef FO2_EFFECT_SPLIT
    const bool screen=std::abs(clip[12])+std::abs(clip[13])+std::abs(clip[14])<1e-6f;
#endif
#ifdef FO2_MASK_SPLIT
    using B=BackendProbe;
    const bool eligible=tested && canBlendMask(draw.raster,bool(draw.depth));
    const bool useMask=eligible && (B::stage==B::MaskBoth ||
        B::stage==(screen ? B::MaskHUD : B::MaskWorld));
    if (auto* f=BakedFrame::recording) {
        if (eligible) ++(screen ? f->maskHUD : f->maskWorld);
        if (useMask) ++f->masked;
    }
    auto& shader=useMask ? (leaf ? maskedLeaf : maskedGeneric) : spriteShader;
#elif defined(FO2_DISCARD_SPLIT)
    auto& shader=discardVariant(spriteShader,screen,leaf);
#elif defined(FO2_BAKED_REPLAY)
    auto& shader=spriteShader; // Preserve historical replay baselines.
#else
    const bool useMask=tested && !BackendProbe::simple() && canBlendMask(draw.raster,bool(draw.depth));
    auto& shader=useMask ? (leaf ? maskedLeaf : maskedGeneric) : spriteShader;
#endif
    if (!use(shader)) return false;
    ++serial;
    glUniform2f(shader.flip, sampled[0] ? 1.f : 0.f, sampled[1] ? 1.f : 0.f);
    if (!raster(draw) || (kind && !bind(draw,0,limits,sampled[0])) || (kind >= 2 && !bind(draw,1,limits,sampled[1]))) return false;
    SpriteParameters params{};
    if (draw.streamKind==Draw::StreamKind::Sprites) {
        if (draw.vsConstants.size()!=sizeof params) return false;
        ++sprites;
        std::memcpy(&params,draw.vsConstants.data(),sizeof params);
    }
    glUniform4fv(shader.spriteTint,1,params.tint);
    setTransform(shader,kind,clip);
    glUniform2f(shader.offset,draw.effects[20],draw.effects[21]);
    if (tested && !leaf) glUniform2f(shader.alpha,op,draw.effects[2]);

    // Rebase the referenced window to 16 bits even for 32-bit source indices.
    // GLES2 has neither core uint indices nor a base-vertex draw.
    const auto stride = draw.strides[0];
    if (!draw.streams[0] || !stride || draw.offsets[0] > draw.streams[0]->bytes.size()) return false;
    const auto& data = draw.streams[0]->bytes;
    const auto capacity = (data.size()-draw.offsets[0])/stride;
    size_t first = draw.vertexStart, count = draw.count;
    if (draw.indices) {
        const auto* src = draw.indices->bytes.data()+size_t(draw.indexStart)*draw.indexSize;
        uint32_t low = UINT32_MAX, high = 0;
        for (unsigned i=0; i<draw.count; ++i) {
            uint32_t value = 0;
            std::memcpy(&value,src+size_t(i)*draw.indexSize,draw.indexSize);
            low = std::min(low,value);
            high = std::max(high,value);
        }
        if (high-low > UINT16_MAX || int64_t(low)+draw.baseVertex < 0 ||
            int64_t(high)+draw.baseVertex >= int64_t(capacity)) return false;
        first = size_t(int64_t(low)+draw.baseVertex);
        count = high-low+1;
        rebased.resize(draw.count);
        for (unsigned i=0; i<draw.count; ++i) {
            uint32_t value = 0;
            std::memcpy(&value,src+size_t(i)*draw.indexSize,draw.indexSize);
            rebased[i] = uint16_t(value-low);
        }
        if (!indices.upload(GL_ELEMENT_ARRAY_BUFFER,rebased.data(),rebased.size()*2,true)) return false;
    }
    if (first > capacity || count > capacity-first ||
        !vertices.upload(GL_ARRAY_BUFFER,data.data()+draw.offsets[0]+first*stride,count*stride,true)) return false;
    auto attribute = [&](GLuint index, GLint n, GLenum type, uintptr_t start) {
        glEnableVertexAttribArray(index);
        glVertexAttribPointer(index,n,type,type == GL_UNSIGNED_BYTE,stride,reinterpret_cast<const void*>(vertices.offset()+start));
    };
    attribute(0,3,GL_FLOAT,0);
    const bool plain=kind==1 && stride==20;
    if (plain) glVertexAttrib4f(1,1,1,1,1);
    else if (kind != 2) attribute(1,4,GL_UNSIGNED_BYTE,12);
    if (kind) attribute(2,2,GL_FLOAT,kind == 2 || plain ? 12 : 16);
    if (kind == 2) attribute(3,2,GL_FLOAT,20);
    const auto topology = draw.primitive == Primitive::Triangles ? GL_TRIANGLES : GL_TRIANGLE_STRIP;
#ifdef FO2_EFFECT_SPLIT
    // See validateSprite and the guest particleStrip predicate. Use the
    // projection row because several overlays retain depth testing.

    // Also include soft indexed sprite batches. Alpha-tested indexed
    // geometry includes track decals, poles and vegetation.
    const bool strip=!draw.indices && topology==GL_TRIANGLE_STRIP && draw.count>=4;
    const bool soft=!tested && draw.indices && topology==GL_TRIANGLES &&
                    draw.count%6==0 && draw.streamKind==Draw::StreamKind::Sprites;
    const bool particle=!screen && !leaf && stride==24 && draw.raster.blendOn &&
        !draw.raster.depthWrite && (strip || soft);
    if (BackendProbe::stage==BackendProbe::StockGLES && BakedFrame::recording &&
        !screen && draw.raster.blendOn)
        std::fprintf(stderr,"[SPRITE] strip=%d indexed=%d stride=%u count=%u test=%d depth=%d particle=%d tex=%ux%u\n",
            topology==GL_TRIANGLE_STRIP,!!draw.indices,unsigned(stride),draw.count,tested,
            draw.raster.depthWrite,particle,draw.textures[0]?draw.textures[0]->width:0,
            draw.textures[0]?draw.textures[0]->height:0);
    if (particle && !BackendProbe::active) ++BackendProbe::particles;
    if (auto* f=BakedFrame::recording) {
        using B=BackendProbe;
        f->classify(tested,draw.raster.blendOn,leaf,screen,particle,
            (B::stage==B::NoPlants && leaf) || (B::stage==B::NoHUD && screen) ||
            (B::stage==B::NoParticles && particle));
    }
#endif
    if (RasterProbe::issue()) {
        if (draw.indices) glDrawElements(topology,draw.count,GL_UNSIGNED_SHORT,reinterpret_cast<const void*>(indices.offset()));
        else glDrawArrays(topology,0,draw.count);
    }
    for (unsigned i=0; i<4; ++i) glDisableVertexAttribArray(i);
    return glGetError() == GL_NO_ERROR;
}
}
