#include "session.h"
#include "session_queue.h"
#include "frame_submission.h"
#include "../render/host_window.h"
#include "../render/display.h"
#include <cstring>

namespace fo2guest::session {
void* guestBase = nullptr;
uint32_t (*allocateGuest)(uint32_t) = nullptr;
void (*freeGuest)(uint32_t) = nullptr;
fo2render::Session hostSession;
bool deviceResetPending = false;
uint64_t presentationEpoch = 0;

static fo2render::Presentation frameSettings(uint32_t address) {
    uint32_t p[11];
    std::memcpy(p, static_cast<const uint8_t*>(guestBase) + address, sizeof(p));
    return {p[0],p[1],p[2],p[9]!=0,p[10]};
}

uint32_t startSession(const std::function<fo2render::Session()>& open) {
    if (fo2guest::SessionQueue::occupied() || hostSession.context) return 0;
    const bool started = !fo2guest::SessionQueue::running();
    if (started) fo2guest::SessionQueue::start();
    try {
        fo2guest::SessionQueue::execute([&] {
            auto next = open();
            if (!next.context || !next.textureBudgetBytes || !fo2guest::SessionQueue::attach(next.context.get())) return;
            hostSession = std::move(next);
            deviceResetPending = false;
        });
    } catch (...) {
        if (started) fo2guest::SessionQueue::stop();
        throw;
    }
    if (!hostSession.context && started) fo2guest::SessionQueue::stop();
    return hostSession.textureBudgetBytes;
}

fo2render::ResetResult orderedReset(bool available, const std::function<fo2render::ResetResult()>& submit) {
    using R = fo2render::ResetResult;
    if (!available) return R::Unavailable;
    if (SessionQueue::recording()) return R::Invalid;
    ++presentationEpoch;
    SessionQueue::invalidate();
    auto status = R::Invalid;
    SessionQueue::execute([&] { status = submit(); });
    if (status == R::Ready || status == R::Lost) deviceResetPending = status == R::Lost;
    return status;
}

fo2render::ResetResult resetFrame(uint32_t settings) {
    auto* context = SessionQueue::current();
    if (!settings || !guestBase || (context && !SessionQueue::valid())) return fo2render::ResetResult::Invalid;
    const auto request = frameSettings(settings);
    return orderedReset(context && fo2render::hostWindow(), [&] {
        return fo2render::resetPresentation(context, request);
    });
}
}

namespace fo2guest {
void configureSessionMemory(void* base, uint32_t (*allocate)(uint32_t), void (*release)(uint32_t)) {
    session::guestBase = base;
    session::allocateGuest = allocate;
    session::freeGuest = release;
}

void shutdownSession() {
    SessionQueue::execute([] {
        SessionQueue::releaseResources();
        session::hostSession = {};
    });
    SessionQueue::stop();
}
}

extern "C" int fo2_session_probe() {
    return fo2render::displayProfile().displayCount() != 0;
}

extern "C" uint32_t fo2_session_open(uint32_t settings) {
    using namespace fo2guest::session;
    auto* window = fo2render::hostWindow();
    if (!window || !settings || !guestBase) return 0;
    const auto request = frameSettings(settings);
    return startSession([=] { return fo2render::openSession(window, request); });
}

extern "C" void fo2_session_close() {
    using namespace fo2guest;
    if (!session::hostSession.context) return;
    SessionQueue::invalidate();
    SessionQueue::execute([] {
        SessionQueue::detach();
        session::hostSession = {};
    });
    SessionQueue::stop();
}

Fo2FrameResult fo2render::submitFramePresent() {
    if (!fo2guest::SessionQueue::running() || !fo2guest::SessionQueue::current() || !hostWindow()) return FO2_FRAME_UNAVAILABLE;
    if (fo2guest::session::deviceResetPending) return FO2_FRAME_RESET;
    fo2guest::SessionQueue::present();
    return FO2_FRAME_QUEUED;
}

bool fo2render::submitFrameReset(uint32_t settings) {
    return fo2guest::session::resetFrame(settings) == ResetResult::Ready;
}
