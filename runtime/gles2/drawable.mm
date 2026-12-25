#include "../host/scene_repeat.h"
#include "../host/frame_pipeline.h"
#include "../host/ios_host.h"
#include "../host/frame_stats.h"
#include <chrono>
#include "drawable.h"
#include "frontend.h"
#include "backend_probe.h"
#include "../render/host_window.h"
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

#ifdef FO2_BAKED_REPLAY
#include "baked_gl.h"
#endif

namespace fo2render::gles2 {
struct WindowView {
    FO2GLESView* view;
    CAEAGLLayer* layer;
    UILabel* fps;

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
    if (!fo2IOSNoOverlays()) {
        UILabel* fps = [[UILabel alloc] initWithFrame:CGRectMake(12,10,86,26)];
        fps.backgroundColor = [UIColor colorWithWhite:0 alpha:0.72];
        fps.textColor = UIColor.whiteColor;
        fps.textAlignment = NSTextAlignmentCenter;
        fps.font = [UIFont monospacedDigitSystemFontOfSize:15 weight:UIFontWeightSemibold];
        fps.layer.cornerRadius = 5;
        fps.clipsToBounds = YES;
        fps.hidden = YES;
        fps.userInteractionEnabled = NO;
        view->fps = fps;
        [view->view addSubview:fps];
    } else std::puts("[FO2 GLES2] UIKit FPS disabled");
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
        auto* stats=fo2host::repeat::enabled() ? &fo2host::repeat::render() : nullptr;
        if (stats) { ++stats->contexts; stats->switches+=context!=previous; }
        fo2host::repeat::Timer timing(stats ? &stats->context : nullptr);
        if (![EAGLContext setCurrentContext:context])
            throw std::runtime_error("Cannot activate GLES2 context");
    }
    ~CurrentContext() {
        fo2host::repeat::Timer timing(fo2host::repeat::enabled() ? &fo2host::repeat::render().context : nullptr);
        [EAGLContext setCurrentContext:previous];
    }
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

    using Clock = std::chrono::steady_clock;
    Clock::time_point sampleStart_{};
    unsigned shownFrames_ = 0;
    void updateFPS() {
        const auto now = Clock::now();
        const double seconds = std::chrono::duration<double>(now-sampleStart_).count();
        if (seconds > 2.0 || sampleStart_ == Clock::time_point{}) {
            sampleStart_ = now;
            shownFrames_ = 0;
            return;
        }
        ++shownFrames_;
        if (seconds < 0.5) return;
        const double rate = shownFrames_/seconds;
        shownFrames_ = 0;
        sampleStart_ = now;
        UILabel* label = view_->fps;
        const bool visible = fo2host::fpsVisible();
        dispatch_async(dispatch_get_main_queue(), ^{
            label.hidden = !visible;
            if (visible) label.text = [NSString stringWithFormat:@"%.1f FPS",rate];
        });
    }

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

    std::unique_ptr<Frame> makeFrame(uint32_t width, uint32_t height, bool depth) {
        if (!limits_.fitsTexture(width, height)) return {};
        auto frame = std::make_unique<Frame>();
        frame->width = width;
        frame->height = height;
        if (!frame->color.allocate(limits_, width, height)) return {};

        glGenFramebuffers(1, &frame->fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, frame->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, frame->color.name(), 0);
        if (depth) {
            glGenRenderbuffers(1, &frame->depth);
            glBindRenderbuffer(GL_RENDERBUFFER, frame->depth);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, width, height);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, frame->depth);
        }
        const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (!frame->fbo || (depth && !frame->depth) ||
            status != GL_FRAMEBUFFER_COMPLETE) {
            glBindFramebuffer(GL_FRAMEBUFFER, frame_ ? frame_->fbo : 0);
            return {};
        }
        return frame;
    }

    struct Target {
        std::weak_ptr<Image> owner;
        uint32_t face, level;
        std::unique_ptr<Frame> frame;
    };
    std::vector<Target> targets_;

    // Keep an attachment alive while its texture survives, even if the
    // guest releases and reacquires the mip view between passes.
    Frame* attachment(const std::shared_ptr<Image>& view) {
        if (!view) return frame_.get();
        auto owner = view->parent ? view->parent : view;
        for (auto it=targets_.begin(); it!=targets_.end();) {
            auto live = it->owner.lock();
            if (!live) { it=targets_.erase(it); continue; }
            if (live == owner && it->face == view->baseFace && it->level == view->baseLevel)
                return it->frame.get();
            ++it;
        }
        auto frame = makeFrame(view->width,view->height,true);
        if (!frame) return nullptr;
        targets_.push_back({owner,view->baseFace,view->baseLevel,std::move(frame)});
        return targets_.back().frame.get();
    }

public:
    EAGLDrawable(EAGLContext* context, WindowView* view) : context_(context), view_(view) {}
    ~EAGLDrawable() override {
        CurrentContext current(context_);
        targets_.clear();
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

    bool clearFrame(const std::shared_ptr<Image>& target, const ClearRegion& region, const Viewport& viewport, const Scissor* rects) override {
        CurrentContext current(context_);
        Frame* surface = attachment(target);
        if (!surface) return false;
        const auto [count, flags, argb, depth, stencil] = region;
        if ((count && !rects) || (flags & ~3u) || ((flags & 2) && !surface->depth)) return false;
        if (!flags) return true;

        glBindFramebuffer(GL_FRAMEBUFFER, surface->fbo);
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

#ifdef FO2_REPLAY_LIMITS
        // Clip in original coordinates. bakeRect scales the scissor once.
        if (savedFull && surface==frame_.get() && BakedFrame::recording)
            surface=savedFull.get();
#endif
        const auto right = std::min(uint64_t(viewport.x) + viewport.width, uint64_t(surface->width));
        const auto bottom = std::min(uint64_t(viewport.y) + viewport.height, uint64_t(surface->height));
        if (right <= viewport.x || bottom <= viewport.y) return true;
        const Scissor clip{int32_t(viewport.x), int32_t(viewport.y), int32_t(right), int32_t(bottom)};
        glEnable(GL_SCISSOR_TEST);
        for (uint32_t i = 0; i < std::max(count, 1u); ++i) {
            const auto& rect = count ? rects[i] : clip;
            const auto x0 = std::max(rect.left, clip.left), x1 = std::min(rect.right, clip.right);
            const auto y0 = std::max(rect.top, clip.top), y1 = std::min(rect.bottom, clip.bottom);
            if (x1 <= x0 || y1 <= y0) continue;
            glScissor(x0, GLint(surface->height) - y1, x1 - x0, y1 - y0);
            glClear(mask);
        }
        glDisable(GL_SCISSOR_TEST);
        return true;
    }

    ResetResult resetPresentation(const Presentation& request) override {
        CurrentContext current(context_);
        const uint32_t width = request.width ? request.width : uint32_t(drawableWidth_);
        const uint32_t height = request.height ? request.height : uint32_t(drawableHeight_);
        auto frame = makeFrame(width,height,request.enableDepth);
        if (!frame) return limits_.fitsTexture(width,height) ? ResetResult::Lost : ResetResult::Invalid;
        targets_.clear();
        frame_ = std::move(frame);
        return ResetResult::Ready;
    }

    bool drawMeshes(bool offscreen, const MeshPacket& packet) override {
        FO2_PIPE_SCOPE(Mesh);
        if (fo2host::repeat::enabled()) ++fo2host::repeat::render().batches;
        CurrentContext current(context_);
        if (!frontend_) frontend_ = std::make_unique<Frontend>();
        Frame* surface = attachment(offscreen ? packet.pass.color : nullptr);
        if (!surface || !surface->depth) return false;
        glBindFramebuffer(GL_FRAMEBUFFER,surface->fbo);
        return frontend_->meshes(packet,limits_,!offscreen);
    }

    bool drawFrontend(bool offscreen, const Draw& draw, fo2scene::FrontendPass pass, const float* clip) override {
        FO2_PIPE_SCOPE(Front);
        CurrentContext current(context_);
        if (!frontend_) frontend_ = std::make_unique<Frontend>();
        Frame* surface = attachment(offscreen ? draw.color : nullptr);
        if (!surface) return false;
        glBindFramebuffer(GL_FRAMEBUFFER,surface->fbo);
        std::array<GLuint,2> sampled{};
        for (unsigned i=0; i<sampled.size(); ++i) {
            if (!draw.textures[i]) continue;
            for (const auto& target : targets_) {
                if (target.face || target.level || target.owner.lock()!=draw.textures[i]) continue;
                if (target.frame.get()==surface) return false;
                sampled[i] = target.frame->color.name();
            }
        }
        return frontend_->draw(draw,pass,clip,limits_,sampled);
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

    void resetGeometryCache(unsigned mib) override {
        CurrentContext current(context_);
        if (frontend_) frontend_->resetGeometryCache(mib);
    }

    CacheSample cacheSample() const override {
        if (!frontend_) return {};
        const auto& s=frontend_->lastGeometry();
        return {s.uploads,s.evicted,s.uploaded,frontend_->residentGeometry()};
    }

#ifdef FO2_BAKED_REPLAY
    std::unique_ptr<Frame> savedFull;
    void clearHoles() {
        CurrentContext current(context_);
        glBindFramebuffer(GL_FRAMEBUFFER,frame_->fbo);
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glClearColor(0,0,0,1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    bool half(bool enable) {
        CurrentContext current(context_);
        if (enable) {
            if (savedFull) return false;
            auto small=makeFrame(frame_->width/2,frame_->height/2,true);
            if (!small) return false;
            std::fprintf(stderr,"[LIMIT] target=%ux%u half=%ux%u\n",frame_->width,frame_->height,small->width,small->height);
            savedFull=std::move(frame_);
            frame_=std::move(small);
        } else if (savedFull) frame_=std::move(savedFull);
        glBindFramebuffer(GL_FRAMEBUFFER,frame_->fbo);
        return glGetError()==GL_NO_ERROR;
    }
    bool submit(const BakedFrame& f) {
        CurrentContext current(context_);
        for (auto& call:f.calls) call();
        return glGetError()==GL_NO_ERROR;
    }
#endif
    void finishReplay(bool release) override {
        CurrentContext current(context_);
        glFinish();
        if (release && BackendProbe::active) {
            for (auto& s:BackendProbe::active->stream) {
                if (s.name) glDeleteBuffers(1,&s.name);
                s.name=0;
            }
        }
    }

    bool present() override {
        CurrentContext current(context_);
        if (frontend_) frontend_->endFrame();
        if (auto* probe=BackendProbe::active) {
            if (probe->mode==BackendProbe::Offscreen) {
                glFlush();
                return glGetError()==GL_NO_ERROR;
            }
            ++probe->shows;
        }
        // Capture only the game framebuffer, before letterboxing and UIKit overlays.
        if (takeScreenshotRequest()) @autoreleasepool {
            Bytes pixels;
            if (readFrame(pixels)) {
                CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
                CGContextRef bitmap = CGBitmapContextCreate(pixels.data(),frame_->width,frame_->height,
                    8,size_t(frame_->width)*4,rgb,kCGImageAlphaNoneSkipLast);
                CGColorSpaceRelease(rgb);
                if (bitmap) {
                    CGImageRef image = CGBitmapContextCreateImage(bitmap);
                    if (image) {
                        NSString* path = [NSString stringWithFormat:@"frame-%06u.png",presentedFrames()+1];
                        NSData* png = UIImagePNGRepresentation([UIImage imageWithCGImage:image]);
                        if ([png writeToFile:path atomically:YES])
                            std::printf("[FO2 GLES2] captured %s\n",path.UTF8String);
                        CGImageRelease(image);
                    }
                    CGContextRelease(bitmap);
                }
            }
        }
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
            { FO2_PIPE_SCOPE(Swap); shown = [context_ presentRenderbuffer:GL_RENDERBUFFER]; }
            if (!shown) drawableSize_ = 0;
            else if (view_->fps) updateFPS();
        }
        glBindFramebuffer(GL_FRAMEBUFFER, frame_->fbo);
        return shown;
    }
};
}

#ifdef FO2_BAKED_REPLAY
void clearThin(Drawable& d) {
    static_cast<EAGLDrawable&>(d).clearHoles();
}
bool halfTarget(Drawable& d,bool enable) {
    return static_cast<EAGLDrawable&>(d).half(enable);
}
bool submitBaked(Drawable& d,const BakedFrame& f) {
    return static_cast<EAGLDrawable&>(d).submit(f);
}
#endif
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
