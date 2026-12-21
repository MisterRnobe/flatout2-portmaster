#include "../runtime/gles2/drawable.h"
#include "../runtime/render/backend.h"
#include "../runtime/render/display.h"
#include "../runtime/render/host_window.h"
#include "../runtime/render/pixel_input.h"
#include <cassert>
#include <future>

using namespace fo2render;
using namespace std::chrono_literals;

namespace fo2render::gles2 {
struct WindowView {};
int drains = 0;
bool show = false;
struct TestDrawable final : Drawable {
    RenderLimits caps = profileLimits(RenderProfile::GLES2);
    const RenderLimits& limits() const override { return caps; }
    uint32_t frameBuffer() const override { return 1; }
    ResetResult resetPresentation(const Presentation& request) override {
        return caps.fitsTexture(request.width, request.height) ? ResetResult::Ready : ResetResult::Invalid;
    }
    void drain() override { ++drains; }
    bool present() override { return show; }
    bool clearFrame(const ClearRegion& region, const Viewport& vp, const Scissor* rects) override {
        return vp.x == 10 && vp.width == 320 && region.count == 1 && rects && rects->top == 12;
    }
};
WindowViewPtr attachWindowView(void*) { return std::make_shared<WindowView>(); }
std::unique_ptr<Drawable> openDrawable(const WindowViewPtr&, const Presentation& request) {
    assert(request.width == 640 && request.height == 360);
    return std::make_unique<TestDrawable>();
}
}

int main() {
    int window;
    setRenderSize(640, 360);
    setHostWindow(&window);
    assert(displayProfile().depth16 && !displayProfile().depth24Stencil8);
    auto session = openSession(&window, {0, 0, 0, true, 0});
    auto* context = session.context.get();
    assert(context && session.textureBudgetBytes == (64u << 20));
    assert(!openSession(&window, {}).context);
    const auto pass = backendRasterPass(context);
    assert(pass.depth && pass.depth->depth && pass.color->width == 640);
    assert(backendAttachment(context, false)->view == pass.color);
    Viewport vp{10, 0, 320, 180, 0, 1};
    backendApplyState(context, {StateField::Viewport, 0, 0, 0, nullptr, &vp});
    Scissor rect{12, 12, 100, 100};
    backendClear(context, {1, 3, 0xff000000, 1, 0}, &rect);
    context->presentQueuedFrame();
    assert(presentedFrames() == 0);

    const auto& controls = backendControls();
    controls.setAppActive(false);
    controls.setAppActive(false);
    assert(gles2::drains == 1);
    std::promise<void> started;
    auto worker = std::async(std::launch::async, [&] {
        started.set_value();
        context->presentQueuedFrame();
    });
    started.get_future().wait();
    assert(worker.wait_for(30ms) == std::future_status::timeout);
    gles2::show = true;
    controls.setAppActive(true);
    worker.get();
    assert(presentedFrames() == 1);
    assert(resetPresentation(context, {4096, 480}) == ResetResult::Invalid);
    assert(backendRasterPass(context).color == pass.color);
    assert(resetPresentation(context, {800, 480}) == ResetResult::Ready);
    const auto updated = backendRasterPass(context);
    assert(updated.color != pass.color && !updated.depth && updated.viewport.width == 800);
    session = {};
    controls.setAppActive(false);
    assert(gles2::drains == 1);
    controls.setAppActive(true);
    assert(openSession(&window, {}).context);
    setHostWindow(nullptr);
}
