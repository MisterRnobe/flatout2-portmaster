#include "frontend.h"
#include <cstdio>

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
varying mediump vec4 tint;
varying mediump vec4 coords;
void main() {
    vec4 p = vec4(position,1.0);
    vec4 q = vec4(dot(p,clip[0]),dot(p,clip[1]),dot(p,clip[2]),dot(p,clip[3]));
    q.xy += pixel*q.w;
    q.z = 2.0*q.z - q.w;
    gl_Position = q;
    tint = color.bgra;
    coords = vec4(uv,maskUV);
}
)";
constexpr char fragment[] = R"(
precision mediump float;
varying mediump vec4 tint;
varying mediump vec4 coords;
uniform sampler2D atlas;
uniform sampler2D mask;
uniform int mode;
uniform vec2 alphaTest;
void main() {
    vec4 c = tint;
    if (mode != 0) {
        vec4 texel = texture2D(atlas,coords.xy);
        if (mode == 1) c *= texel;
        if (mode == 2) c = vec4(texel.rgb,texel.a*texture2D(mask,coords.zw).a);
        if (mode == 3) c = vec4(texel.rgb*texture2D(mask,coords.xy).rgb,texel.a*tint.a);
    }
    float op = alphaTest.x;
    float a = floor(c.a*255.0+0.5);
    float ref = floor(alphaTest.y*255.0+0.5);
    if (op == 1.0 || (op == 2.0 && a >= ref) || (op == 3.0 && a != ref) ||
        (op == 4.0 && a > ref) || (op == 5.0 && a <= ref) ||
        (op == 6.0 && a == ref) || (op == 7.0 && a < ref)) discard;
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
    if (r.scissorOn) {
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

Frontend::~Frontend() { glDeleteProgram(program); }

bool Frontend::initialize() {
    const GLuint vs = compile(GL_VERTEX_SHADER,vertex);
    const GLuint fs = compile(GL_FRAGMENT_SHADER,fragment);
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
        std::fprintf(stderr,"[FO2 GLES2] Menu program: %s\n",log);
        glDeleteProgram(program);
        program = 0;
        return false;
    }
    glUseProgram(program);
    glUniform1i(glGetUniformLocation(program,"atlas"),0);
    glUniform1i(glGetUniformLocation(program,"mask"),1);
    matrix = glGetUniformLocation(program,"clip[0]");
    offset = glGetUniformLocation(program,"pixel");
    mode = glGetUniformLocation(program,"mode");
    alpha = glGetUniformLocation(program,"alphaTest");
    return true;
}

bool Frontend::bind(const Draw& draw, unsigned slot, const RenderLimits& limits) {
    // prepareFrontend permits an empty atlas only for an orthographic fade.
    static const auto black = [] {
        auto pixel = std::make_shared<Image>();
        pixel->rgba = {{0,0,0,255}};
        return pixel;
    }();
    const auto& image = draw.textures[slot] ? draw.textures[slot] : black;
    if (!image || image->faces != 1 || image->rgba.empty() || image->rgba[0].empty()) return false;
    const auto w = image->width, h = image->height;
    const bool pot = !(w&(w-1)) && !(h&(h-1));
    glActiveTexture(GL_TEXTURE0+slot);
    auto found = cache.find(image.get());
    if (found != cache.end() && found->second.owner.expired()) {
        resident -= found->second.bytes;
        cache.erase(found);
    }
    auto& entry = cache[image.get()];
    entry.touched = serial;
    if (!entry.texture.name()) {
        size_t charge = size_t(w)*h*4;
        if (pot) for (unsigned i=1; i<image->levels; ++i)
            charge += size_t(std::max(1u,w>>i))*std::max(1u,h>>i)*4;
        while (resident+charge > limits.textureBudgetBytes) {
            auto oldest = cache.end();
            for (auto it=cache.begin(); it!=cache.end(); ++it) {
                if (it->second.touched == serial) continue;
                if (oldest == cache.end() || it->second.touched < oldest->second.touched) oldest = it;
            }
            if (oldest == cache.end()) return false;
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
        const auto& base = image->rgba[0];
        if (!entry.texture.upload({base.data(),base.size(),w*4,h,w*4})) return false;
        entry.mipmapped = false;
        if (pot) for (unsigned i=1; i<image->levels; ++i) {
            const auto mw = std::max(1u,w>>i), mh = std::max(1u,h>>i);
            const auto& pixels = image->rgba.at(i);
            if (pixels.size() != size_t(mw)*mh*4) break;
            glTexImage2D(GL_TEXTURE_2D,i,GL_RGBA,mw,mh,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
            if (mw == 1 && mh == 1) entry.mipmapped = true;
        }
        if (glGetError() != GL_NO_ERROR) return false;
        entry.version = image->version;
    }
    const auto& sampler = draw.samplers[slot];
    GLenum min = sampler.minLinear ? GL_LINEAR : GL_NEAREST;
    if (sampler.mipEnabled && entry.mipmapped) {
        if (sampler.mipLinear) min = sampler.minLinear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR;
        else min = sampler.minLinear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST;
    }
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,min);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,sampler.magLinear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,wrap(sampler.address[0],pot));
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,wrap(sampler.address[1],pot));
    return true;
}

bool Frontend::draw(const Draw& draw, fo2scene::FrontendPass pass, const float* clip, const RenderLimits& limits) {
    using Pass = fo2scene::FrontendPass;
    GLint kind;
    switch (pass) {
    case Pass::Color: kind = 0; break;
    case Pass::Modulate: kind = 1; break;
    case Pass::Masked: kind = 2; break;
    case Pass::Flare: kind = 3; break;
    default: return false;
    }
    if (!program && !initialize()) return false;
    glUseProgram(program);
    ++serial;
    if (!raster(draw) || (kind && !bind(draw,0,limits)) || (kind >= 2 && !bind(draw,1,limits))) return false;
    glUniform4fv(matrix,4,clip);
    glUniform2f(offset,draw.effects[20],draw.effects[21]);
    glUniform1i(mode,kind);
    glUniform2f(alpha,draw.effects[0] ? draw.effects[1] : 0,draw.effects[2]);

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
        glVertexAttribPointer(index,n,type,type == GL_UNSIGNED_BYTE,stride,reinterpret_cast<const void*>(start));
    };
    attribute(0,3,GL_FLOAT,0);
    if (kind != 2) attribute(1,4,GL_UNSIGNED_BYTE,12);
    if (kind) attribute(2,2,GL_FLOAT,kind == 2 ? 12 : 16);
    if (kind == 2) attribute(3,2,GL_FLOAT,20);
    const auto topology = draw.primitive == Primitive::Triangles ? GL_TRIANGLES : GL_TRIANGLE_STRIP;
    if (draw.indices) glDrawElements(topology,draw.count,GL_UNSIGNED_SHORT,nullptr);
    else glDrawArrays(topology,0,draw.count);
    for (unsigned i=0; i<4; ++i) glDisableVertexAttribArray(i);
    return glGetError() == GL_NO_ERROR;
}
}
