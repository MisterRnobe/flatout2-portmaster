#include "drawable.h"
#include "frontend.h"
#include "../render/presentation_fit.h"
#include <SDL.h>
#include <SDL_syswm.h>
#import <OpenGLES/ES2/gl.h>
#import <OpenGLES/EAGL.h>
#import <QuartzCore/CAEAGLLayer.h>
#include <atomic>
#include <cstdio>

@interface FO2GLESView : UIView
- (uint64_t)pixelSize;
@end

@implementation FO2GLESView {
    std::atomic<uint64_t> _pixelSize;
}
+ (Class)layerClass { return [CAEAGLLayer class]; }
- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) std::atomic_init(&_pixelSize, uint64_t{0});
    return self;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    const uint32_t width = uint32_t(self.bounds.size.width * self.contentScaleFactor);
    const uint32_t height = uint32_t(self.bounds.size.height * self.contentScaleFactor);
    _pixelSize.store((uint64_t(width) << 32) | height);
}
- (uint64_t)pixelSize { return _pixelSize.load(); }
@end

namespace fo2render::gles2 {
struct WindowView {
    FO2GLESView* view;
    CAEAGLLayer* layer;

    ~WindowView() { [view removeFromSuperview]; }
};

WindowViewPtr attachWindowView(void* sdlWindow) {
    SDL_SysWMinfo info{};
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(static_cast<SDL_Window*>(sdlWindow), &info) ||
        info.subsystem != SDL_SYSWM_UIKIT)
        return {};
    UIWindow* window = info.info.uikit.window;
    UIView* parent = window.rootViewController.view;
    if (!parent) return {};
    auto view = std::make_shared<WindowView>();
    view->view = [[FO2GLESView alloc] initWithFrame:parent.bounds];
    view->view.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    view->view.userInteractionEnabled = NO;
    view->view.contentScaleFactor = window.screen.scale;
    view->layer = (CAEAGLLayer*)view->view.layer;
    view->layer.opaque = YES;
    view->layer.drawableProperties = @{
        kEAGLDrawablePropertyRetainedBacking: @NO,
        kEAGLDrawablePropertyColorFormat: kEAGLColorFormatRGBA8,
    };
    [parent insertSubview:view->view atIndex:0];
    [view->view setNeedsLayout];
    [view->view layoutIfNeeded];
    return view;
}

namespace {
GLuint presentationProgram() {
    constexpr char vertex[] = R"(
        attribute vec2 position;
        varying mediump vec2 uv;
        void main() {
            gl_Position = vec4(position, 0.0, 1.0);
            uv = position * 0.5 + 0.5;
        }
    )";
    constexpr char fragment[] = R"(
        precision mediump float;
        varying mediump vec2 uv;
        uniform sampler2D frame;
        void main() {
            gl_FragColor = vec4(texture2D(frame, uv).rgb, 1.0);
        }
    )";
    const GLuint vs = compile(GL_VERTEX_SHADER, vertex);
    const GLuint fs = compile(GL_FRAGMENT_SHADER, fragment);
    GLuint program = 0;
    if (vs && fs) {
        program = glCreateProgram();
        glAttachShader(program, vs);
        glAttachShader(program, fs);
        glBindAttribLocation(program, 0, "position");
        glLinkProgram(program);
        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) {
            GLchar log[512]{};
            glGetProgramInfoLog(program, sizeof(log), nullptr, log);
            std::fprintf(stderr, "[FO2 GLES2] Presentation program: %s\n", log);
            glDeleteProgram(program);
            program = 0;
        }
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return program;
}

struct Frame {
    GLuint fbo = 0, depth = 0;
    TextureStorage color;
    uint32_t width = 0, height = 0;
    ~Frame() {
        glDeleteFramebuffers(1, &fbo);
        glDeleteRenderbuffers(1, &depth);
    }
};

// Only one thread may own the context. The session gate serializes these
// scopes with the UIKit suspension callback, which must finish pending GL work.
struct CurrentContext {
    EAGLContext* previous = [EAGLContext currentContext];
    explicit CurrentContext(EAGLContext* context) {
        if (![EAGLContext setCurrentContext:context])
            throw std::runtime_error("Cannot activate GLES2 context");
    }
    ~CurrentContext() { [EAGLContext setCurrentContext:previous]; }
};

class EAGLDrawable final : public Drawable {
    EAGLContext* context_;
    WindowView* view_; // Owned by the UI thread through renderer shutdown.
    RenderLimits limits_{};
    std::unique_ptr<Frame> frame_;
    GLuint windowFBO_ = 0, windowColor_ = 0, program_ = 0;
    std::unique_ptr<BufferStorage> quad_;
    std::unique_ptr<Frontend> frontend_;
    GLint drawableWidth_ = 0, drawableHeight_ = 0;
    uint64_t drawableSize_ = 0;

    bool resizeDrawable() {
        const auto size = [view_->view pixelSize];
        if (!size) return false;
        if (drawableSize_ == size) return true;
        glBindRenderbuffer(GL_RENDERBUFFER, windowColor_);
        drawableSize_ = 0;
        if (![context_ renderbufferStorage:GL_RENDERBUFFER fromDrawable:view_->layer]) return false;
        glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &drawableWidth_);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &drawableHeight_);
        glBindFramebuffer(GL_FRAMEBUFFER, windowFBO_);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, windowColor_);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
        drawableSize_ = size;
        return true;
    }

public:
    EAGLDrawable(EAGLContext* context, WindowView* view) : context_(context), view_(view) {}
    ~EAGLDrawable() override {
        CurrentContext current(context_);
        frame_.reset();
        frontend_.reset();
        quad_.reset();
        glDeleteProgram(program_);
        glDeleteFramebuffers(1, &windowFBO_);
        glDeleteRenderbuffers(1, &windowColor_);
    }

    bool initialize(const Presentation& request) {
        GLint texture = 0, attributes = 0, samplers = 0, vertexVectors = 0, fragmentVectors = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &texture);
        glGetIntegerv(GL_MAX_VERTEX_ATTRIBS, &attributes);
        glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &samplers);
        glGetIntegerv(GL_MAX_VERTEX_UNIFORM_VECTORS, &vertexVectors);
        glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_VECTORS, &fragmentVectors);
        limits_ = profileLimits(RenderProfile::GLES2).constrainedBy({
            uint32_t(texture), 64u << 20, {true,false,false,false},
            {uint32_t(attributes), uint32_t(samplers), uint64_t(vertexVectors)*16,
             uint64_t(fragmentVectors)*16}, 0});
        program_ = presentationProgram();
        if (!program_) return false;
        glUseProgram(program_);
        glUniform1i(glGetUniformLocation(program_, "frame"), 0);
        constexpr GLfloat quad[] = {-1,-1, 1,-1, -1,1, 1,1};
        quad_ = std::make_unique<BufferStorage>();
        if (!quad_->upload(GL_ARRAY_BUFFER, quad, sizeof(quad), false)) return false;
        glGenFramebuffers(1, &windowFBO_);
        glGenRenderbuffers(1, &windowColor_);
        return windowFBO_ && windowColor_ && resizeDrawable() &&
            resetPresentation(request) == ResetResult::Ready;
    }

    uint32_t frameBuffer() const override { return frame_->fbo; }
    const RenderLimits& limits() const override { return limits_; }

    bool clearFrame(const ClearRegion& region, const Viewport& viewport, const Scissor* rects) override {
        CurrentContext current(context_);
        const auto [count, flags, argb, depth, stencil] = region;
        if ((count && !rects) || (flags & ~3u) || ((flags & 2) && !frame_->depth)) return false;
        if (!flags) return true;

        glBindFramebuffer(GL_FRAMEBUFFER, frame_->fbo);
        GLbitfield mask = 0;
        if (flags & 1) {
            mask |= GL_COLOR_BUFFER_BIT;
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glClearColor(float(argb >> 16 & 255) / 255, float(argb >> 8 & 255) / 255,
                         float(argb & 255) / 255, float(argb >> 24) / 255);
        }
        if (flags & 2) {
            mask |= GL_DEPTH_BUFFER_BIT;
            glDepthMask(GL_TRUE);
            glClearDepthf(depth);
        }

        const auto right = std::min(uint64_t(viewport.x) + viewport.width, uint64_t(frame_->width));
        const auto bottom = std::min(uint64_t(viewport.y) + viewport.height, uint64_t(frame_->height));
        if (right <= viewport.x || bottom <= viewport.y) return true;
        const Scissor clip{int32_t(viewport.x), int32_t(viewport.y), int32_t(right), int32_t(bottom)};
        glEnable(GL_SCISSOR_TEST);
        for (uint32_t i = 0; i < std::max(count, 1u); ++i) {
            const auto& rect = count ? rects[i] : clip;
            const auto x0 = std::max(rect.left, clip.left), x1 = std::min(rect.right, clip.right);
            const auto y0 = std::max(rect.top, clip.top), y1 = std::min(rect.bottom, clip.bottom);
            if (x1 <= x0 || y1 <= y0) continue;
            glScissor(x0, GLint(frame_->height) - y1, x1 - x0, y1 - y0);
            glClear(mask);
        }
        glDisable(GL_SCISSOR_TEST);
        return true;
    }

    ResetResult resetPresentation(const Presentation& request) override {
        CurrentContext current(context_);
        const uint32_t width = request.width ? request.width : uint32_t(drawableWidth_);
        const uint32_t height = request.height ? request.height : uint32_t(drawableHeight_);
        if (!limits_.fitsTexture(width, height)) return ResetResult::Invalid;
        auto frame = std::make_unique<Frame>();
        frame->width = width;
        frame->height = height;
        if (!frame->color.allocate(limits_, width, height)) return ResetResult::Lost;

        glGenFramebuffers(1, &frame->fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, frame->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, frame->color.name(), 0);
        if (request.enableDepth) {
            glGenRenderbuffers(1, &frame->depth);
            glBindRenderbuffer(GL_RENDERBUFFER, frame->depth);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, width, height);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, frame->depth);
        }
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (!frame->fbo || (request.enableDepth && !frame->depth) ||
            status != GL_FRAMEBUFFER_COMPLETE) {
            glBindFramebuffer(GL_FRAMEBUFFER, frame_ ? frame_->fbo : 0);
            return ResetResult::Lost;
        }
        frame_ = std::move(frame);
        return ResetResult::Ready;
    }

    bool drawFrontend(const Draw& draw, fo2scene::FrontendPass pass, const float* clip) override {
        CurrentContext current(context_);
        if (!frontend_) frontend_ = std::make_unique<Frontend>();
        glBindFramebuffer(GL_FRAMEBUFFER,frame_->fbo);
        return frontend_->draw(draw,pass,clip,limits_);
    }

    bool readFrame(Bytes& pixels) override {
        CurrentContext current(context_);
        glBindFramebuffer(GL_FRAMEBUFFER,frame_->fbo);
        const size_t pitch = size_t(frame_->width)*4;
        pixels.resize(pitch*frame_->height);
        glReadPixels(0,0,frame_->width,frame_->height,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        if (glGetError() != GL_NO_ERROR) return false;
        for (unsigned y=0; y<frame_->height/2; ++y) {
            auto* row = pixels.data()+pitch*y;
            std::swap_ranges(row,row+pitch,pixels.data()+pitch*(frame_->height-1-y));
        }
        return true;
    }

    void drain() override {
        CurrentContext current(context_);
        glFinish();
        drawableSize_ = 0;
    }

    bool present() override {
        CurrentContext current(context_);
        bool shown = false;
        const bool available = resizeDrawable();
        if (available) {
            glBindFramebuffer(GL_FRAMEBUFFER, windowFBO_);
            glDisable(GL_SCISSOR_TEST);
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_STENCIL_TEST);
            glDisable(GL_BLEND);
            glDisable(GL_CULL_FACE);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);

            const auto rect = fitPresentation(frame_->width, frame_->height, drawableWidth_, drawableHeight_);
            glViewport(rect.x, rect.y, rect.width, rect.height);
            glUseProgram(program_);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, frame_->color.name());
            glBindBuffer(GL_ARRAY_BUFFER, quad_->name());
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            glDisableVertexAttribArray(0);
            glBindRenderbuffer(GL_RENDERBUFFER, windowColor_);
            shown = [context_ presentRenderbuffer:GL_RENDERBUFFER];
            if (!shown) drawableSize_ = 0;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, frame_->fbo);
        return shown;
    }
};
}

std::unique_ptr<Drawable> openDrawable(const WindowViewPtr& view, const Presentation& request) {
    if (!view) return {};
    auto* context = [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES2];
    if (!context) return {};
    CurrentContext current(context);
    auto drawable = std::make_unique<EAGLDrawable>(context, view.get());
    if (!drawable->initialize(request)) return {};
    return drawable;
}
}
