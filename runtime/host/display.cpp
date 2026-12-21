#include "../render/host_window.h"
#include "../render/display.h"
#include <atomic>

namespace {
std::atomic<void*> window{nullptr};
std::atomic<uint64_t> size{(uint64_t{1280} << 32) | 800};
std::atomic<bool> capture{false};
}

namespace fo2render {
void setHostWindow(void* next) {
    // The UI thread owns both calls. Never publish a partially prepared view.
    if (window.exchange(nullptr)) destroyWindowView();
    if (next) {
        prepareWindowView(next);
        window.store(next);
    }
}

void* hostWindow() { return window.load(); }

void setRenderSize(uint32_t width, uint32_t height) {
    size.store((uint64_t(width) << 32) | height);
}

DisplayProfile displayProfile() {
    const auto dimensions = size.load();
    return backendDisplayProfile(uint32_t(dimensions >> 32), uint32_t(dimensions));
}

void requestScreenshot() { capture.store(true); }
bool takeScreenshotRequest() { return capture.exchange(false); }
}
