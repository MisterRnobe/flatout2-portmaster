#pragma once
#include <cstdint>
#include <memory>
#include <stdexcept>

namespace fo2render {
struct CommandContext;
// Zero dimensions select the display defaults. Formats are engine storage tags.
struct Presentation {
    uint32_t width, height, colorFormat;
    bool enableDepth;
    uint32_t depthFormat;
};
struct Session {
    std::shared_ptr<CommandContext> context;
    uint32_t textureBudgetBytes=0;
};
Session openSession(void* window, const Presentation&);
enum class ResetResult { Ready, Lost, Unavailable, Invalid };
// Commands borrow the context until ordered retirement. CPU-only contexts
// can participate in recording without providing a presentation surface.
struct CommandContext {
    virtual ~CommandContext() = default;
    virtual ResetResult resetPresentation(const Presentation&) { return ResetResult::Unavailable; }
    virtual void presentQueuedFrame() { throw std::logic_error("Context cannot present"); }
};
inline ResetResult resetPresentation(CommandContext* context, const Presentation& request) {
    return context ? context->resetPresentation(request) : ResetResult::Unavailable;
}
}
