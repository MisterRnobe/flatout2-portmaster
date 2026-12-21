#pragma once
#include <cstdint>

namespace fo2render {
// The host owns the SDL window. Attach on the UI thread before game
// startup. Detach after draining the renderer and before SDL teardown.
// Defined by the selected backend. Only the UI thread manages the view.
void prepareWindowView(void* window);
void destroyWindowView();
void requestScreenshot();
bool takeScreenshotRequest();
void setHostWindow(void* window);
void* hostWindow();
void setRenderSize(uint32_t width,uint32_t height);
uint32_t presentedFrames();
}
