#pragma once

#include "../render/capabilities.h"
#include "../render/frame_commands.h"
#include "../render/presentation.h"
#include "../render/view.h"
#include "../render/scene_packet.h"

namespace fo2scene { enum class FrontendPass; }

namespace fo2render::gles2 {

// Attach to an SDL UIKit window on the UI thread, before the touch overlays.
// Release the view on the UI thread after the render session has drained.
struct WindowView;
using WindowViewPtr = std::shared_ptr<WindowView>;
WindowViewPtr attachWindowView(void* sdlWindow);

// The ordered render consumer owns the current EAGL context and all GL objects.
// The drawable backs logical formats with RGBA8 and optional depth-only D16.
// Callers must rebind the draw state after a clear or present.
struct CacheSample {
    unsigned uploads=0, evictions=0;
    size_t bytes=0, resident=0;
};

class Drawable {
public:
    virtual ~Drawable() = default;
    virtual ResetResult resetPresentation(const Presentation&) = 0;
    virtual bool drawMeshes(bool offscreen, const MeshPacket&) = 0;
    virtual bool drawFrontend(bool offscreen, const Draw&, fo2scene::FrontendPass, const float* clip) = 0;
    virtual bool readFrame(Bytes&) = 0;
    virtual void resetGeometryCache(unsigned) {}
    virtual CacheSample cacheSample() const { return {}; }
    virtual bool present() = 0;
    virtual void finishReplay(bool) {}
    virtual void drain() = 0;
    virtual uint32_t frameBuffer() const = 0;
    virtual const RenderLimits& limits() const = 0;
    virtual bool clearFrame(const std::shared_ptr<Image>& target, const ClearRegion&, const Viewport&, const Scissor*) = 0;
};
std::unique_ptr<Drawable> openDrawable(const WindowViewPtr&, const Presentation&);

}
