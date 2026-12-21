#include "drawable.h"
#include "../host/frame_stats.h"
#include "../render/activity_gate.h"
#include "../render/backend.h"
#include "../render/display.h"
#include "../render/host_window.h"
#include "../render/pixel_input.h"
#include "../render/state_values.h"
#include <atomic>

namespace fo2render {
namespace {
ActivityGate activity;
gles2::WindowViewPtr view;
std::atomic<bool> racing{false};
// The guest owns one ordered session. Access this pointer only under activity.
gles2::Drawable* activeDrawable = nullptr;

Presentation resolveSize(Presentation request) {
    const auto profile = displayProfile();
    if (!request.width) request.width = profile.width;
    if (!request.height) request.height = profile.height;
    return request;
}

struct FrameContext final : CommandContext, StateRecorder<StateValues> {
    std::unique_ptr<gles2::Drawable> drawable;
    std::shared_ptr<BackendSurface> color, depth;

    void configure(const Presentation& request) {
        auto attachment = [&](bool isDepth) {
            auto image = std::make_shared<Image>();
            image->width = request.width;
            image->height = request.height;
            image->depth = isDepth;
            return std::make_shared<BackendSurface>(std::move(image));
        };
        color = attachment(false);
        depth = request.enableDepth ? attachment(true) : nullptr;
        state = {};
        state.colorTarget = color->view;
        state.depthTarget = depth ? depth->view : nullptr;
        state.viewport = {0, 0, request.width, request.height, 0, 1};
        state.scissor = {0, 0, int32_t(request.width), int32_t(request.height)};
        initializeState(state, request.enableDepth);
    }

    ~FrameContext() override {
        auto lease = activity.enter();
        if (activeDrawable == drawable.get()) activeDrawable = nullptr;
        drawable.reset();
    }

    ResetResult resetPresentation(const Presentation& settings) override {
        auto lease = activity.enter();
        const auto request = resolveSize(settings);
        const auto result = drawable->resetPresentation(request);
        if (result == ResetResult::Ready) configure(request);
        return result;
    }

    void presentQueuedFrame() override {
        auto lease = activity.enter();
        if (drawable->present()) fo2host::publishFrame();
    }
};

void setActive(bool active) {
    activity.setActive(active, [] {
        if (activeDrawable) activeDrawable->drain();
    });
}
}

const BackendControls& backendControls() {
    static const BackendControls controls{
        [] { return racing.load(); }, [](bool value) { racing.store(value); }, setActive
    };
    return controls;
}

int checkBackendArguments(int, char**, bool) { return -1; }

void prepareWindowView(void* window) {
    view = gles2::attachWindowView(window);
    if (!view) throw std::runtime_error("Cannot attach GLES2 view to SDL window");
}

void destroyWindowView() { view.reset(); }

DisplayProfile backendDisplayProfile(uint32_t width, uint32_t height) {
    constexpr auto limits = profileLimits(RenderProfile::GLES2);
    return {width, height, 60, "OpenGL ES 2.0", "Apple OpenGL ES", "Display",
            0x106b, limits.textureDimension, 1, true, false, false, false};
}

Session openSession(void* window, const Presentation& settings) {
    auto lease = activity.enter();
    if (!window || window != hostWindow() || !view || activeDrawable) return {};
    const auto request = resolveSize(settings);
    auto drawable = gles2::openDrawable(view, request);
    if (!drawable) return {};
    const auto budget = drawable->limits().textureBudgetBytes;
    auto context = std::make_shared<FrameContext>();
    context->configure(request);
    context->drawable = std::move(drawable);
    activeDrawable = context->drawable.get();
    return {std::move(context), budget};
}
}

using namespace fo2render;

void backendClear(CommandContext* raw, const ClearRegion& region, const Scissor* rects) {
    auto lease = activity.enter();
    auto& context = *static_cast<FrameContext*>(raw);
    if (!context.drawable->clearFrame(region, context.state.viewport, rects))
        throw std::runtime_error("Unsupported GLES2 framebuffer clear");
}

RasterPass backendRasterPass(CommandContext* raw) {
    return static_cast<FrameContext*>(raw)->state.rasterPass();
}

std::shared_ptr<BackendSurface> backendAttachment(CommandContext* raw, bool depth) {
    auto& context = *static_cast<FrameContext*>(raw);
    return depth ? context.depth : context.color;
}

void backendApplyState(CommandContext* raw, const StateUpdate& update) {
    auto& context = *static_cast<FrameContext*>(raw);
    if (!context.applyValue(update))
        throw std::runtime_error("Unsupported GLES2 resource state");
}

bool backendReadState(const CommandContext* raw, const StateRead& read, void* out) {
    if (!out) return false;
    const auto& state = static_cast<const FrameContext*>(raw)->state;
    switch (read.field) {
    case StateField::Viewport: std::memcpy(out, &state.viewport, sizeof state.viewport); break;
    case StateField::Scissor: std::memcpy(out, &state.scissor, sizeof state.scissor); break;
    default: return false;
    }
    return true;
}
