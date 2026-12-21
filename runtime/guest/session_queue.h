#pragma once
#include "../render/presentation.h"
#include <functional>

namespace fo2guest {
// The queue borrows the session's context until detach runs on the worker.
// execute waits for all earlier work and propagates worker errors.
struct SessionQueue {
    static bool running();
    static bool occupied();
    static void start();
    static void stop();
    static void execute(std::function<void()>);
    static bool attach(fo2render::CommandContext*);
    static void invalidate();
    static void detach();
    static void releaseResources();
    static fo2render::CommandContext* current();
    static bool valid();
    static bool recording();
    static void present();
};

namespace session {
extern void* guestBase;
extern uint32_t (*allocateGuest)(uint32_t);
extern void (*freeGuest)(uint32_t);
extern fo2render::Session hostSession;
extern bool deviceResetPending;
extern uint64_t presentationEpoch;

uint32_t startSession(const std::function<fo2render::Session()>& open);
fo2render::ResetResult orderedReset(bool available, const std::function<fo2render::ResetResult()>& submit);
fo2render::ResetResult resetFrame(uint32_t settings);
}
}
