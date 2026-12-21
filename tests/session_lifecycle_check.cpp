#include "../runtime/guest/session.h"
#include "../runtime/guest/session_queue.h"
#include "../runtime/guest/frame_submission.h"
#include "../runtime/render/display.h"
#include "../runtime/render/host_window.h"
#include "../runtime/host/thread_stats.h"
#include <cassert>
#include <cstring>
#include <thread>

using namespace fo2render;
namespace {
int window, prepared, destroyed, started, stopped, invalidated, released, presented, resets;
bool running, recording, refuse, worker, failView;
CommandContext* active;
ResetResult result = ResetResult::Ready;
struct Context final : CommandContext {
    ~Context() override { assert(worker && !active); ++released; }
    void presentQueuedFrame() override { assert(worker); ++presented; }
    ResetResult resetPresentation(const Presentation& p) override {
        assert(worker && p.width == 640 && p.height == 360);
        ++resets;
        return result;
    }
};
void execute(std::function<void()> job) {
    assert(!worker);
    worker = true;
    try { job(); } catch (...) { worker = false; throw; }
    worker = false;
}
}

namespace fo2render {
DisplayProfile backendDisplayProfile(uint32_t w, uint32_t h) {
    DisplayProfile p{};
    p.width = w;
    p.height = h;
    return p;
}
void prepareWindowView(void* w) {
    assert(w == &window && !hostWindow());
    if (failView) throw std::runtime_error("view");
    ++prepared;
}
void destroyWindowView() { assert(!hostWindow()); ++destroyed; }
Session openSession(void* w, const Presentation& p) {
    assert(running && worker && w == &window && !active);
    assert(p.width == 640 && p.height == 360 && p.colorFormat == 21 && p.enableDepth && p.depthFormat == 75);
    return {std::make_shared<Context>(), 123};
}
}

bool fo2guest::SessionQueue::running() {
    return ::running;
}
bool fo2guest::SessionQueue::occupied() {
    return active != nullptr;
}
void fo2guest::SessionQueue::start() {
    assert(!::running); ::running = true; ++started;
}
void fo2guest::SessionQueue::stop() {
    assert(!active && !worker);
    if (::running) { ++stopped; ::running = false; fo2host::clearGameThread(); }
}
void fo2guest::SessionQueue::execute(std::function<void()> job) {
    ::execute(std::move(job));
}
bool fo2guest::SessionQueue::attach(CommandContext* next) {
    assert(worker && !active);
    if (refuse) return false;
    active = next;
    return true;
}
void fo2guest::SessionQueue::invalidate() {
    assert(!worker); ++invalidated;
}
void fo2guest::SessionQueue::detach() {
    assert(worker); active = nullptr;
}
void fo2guest::SessionQueue::releaseResources() {
    assert(worker); active = nullptr;
}
fo2render::CommandContext* fo2guest::SessionQueue::current() {
    return active;
}
bool fo2guest::SessionQueue::valid() {
    return active != nullptr;
}
bool fo2guest::SessionQueue::recording() {
    return ::recording;
}
void fo2guest::SessionQueue::present() {
    fo2host::noteGameThread();
    ::execute([] { active->presentQueuedFrame(); });
}

int main() {
    unsigned char memory[64]{};
    uint32_t settings[11]{640,360,21,0,0,0,0,0,0,1,75};
    std::memcpy(memory+1,settings,sizeof settings);
    fo2guest::configureSessionMemory(memory,nullptr,nullptr);
    setRenderSize(640,360);
    assert(displayProfile().width == 640 && displayProfile().height == 360);
    assert(fo2_session_probe() && !fo2_session_open(1) && !started);
    assert(submitFramePresent() == FO2_FRAME_UNAVAILABLE);
    setHostWindow(&window);
    failView = true;
    try { setHostWindow(&window); assert(false); } catch (const std::runtime_error&) {}
    assert(!hostWindow() && destroyed == 1);
    failView = false;
    setHostWindow(&window);
    assert(!takeScreenshotRequest());
    requestScreenshot();
    requestScreenshot();
    assert(takeScreenshotRequest() && !takeScreenshotRequest());
    refuse = true;
    assert(!fo2_session_open(1) && !running && released == 1);
    refuse = false;
    assert(fo2_session_open(1) == 123 && !fo2_session_open(1));
    assert(submitFramePresent() == FO2_FRAME_QUEUED && nfsIsGameThread());
    recording = true;
    assert(!submitFrameReset(1) && !invalidated && !resets);
    recording = false;
    result = ResetResult::Lost;
    assert(!submitFrameReset(1) && submitFramePresent() == FO2_FRAME_RESET && presented == 1);
    result = ResetResult::Ready;
    assert(submitFrameReset(1) && invalidated == 2 && resets == 2);
    assert(submitFramePresent() == FO2_FRAME_QUEUED && presented == 2);
    fo2_session_close();
    fo2_session_close();
    assert(!nfsIsGameThread() && !active && released == 2);
    std::thread second([] {
        assert(!nfsIsGameThread() && fo2_session_open(1) == 123);
        assert(submitFramePresent() == FO2_FRAME_QUEUED && nfsIsGameThread());
        fo2guest::shutdownSession();
        assert(!nfsIsGameThread());
    });
    second.join();
    fo2guest::shutdownSession();
    assert(!running && started == 3 && stopped == 3 && released == 3);
    setHostWindow(nullptr);
    setHostWindow(nullptr);
    assert(prepared == 2 && destroyed == 2);
}
