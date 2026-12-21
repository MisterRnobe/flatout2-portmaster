#include "../runtime/guest/session_queue.h"
#include "../runtime/render/backend_controls.h"
#include "../runtime/render/ray_only_scope.h"
#include "../runtime/render/trace_scene.h"
#include <cassert>
#include <cstdlib>
#include <thread>

// The actual producer and consumer run without the guest machine or window.
void requestGuestRuntimeStop() { std::abort(); }
void waitWithoutGuestMachine(const std::function<void()>& wait) { wait(); }
namespace fo2host {
void noteGameThread() {}
void clearGameThread() {}
}
namespace fo2guest {
void reportRegisters() {}
namespace session {
bool deviceResetPending=false;
void (*freeGuest)(uint32_t)=nullptr;
}
}

static thread_local int tag=0;
extern "C" int fo2OffcameraRayOnlyDraw() { return tag; }

namespace fo2render {
static bool race=false, active=true;
static unsigned changes=0;
const BackendControls& backendControls() {
    static const BackendControls controls{
        [] { return race; },
        [](bool value) { race=value; ++changes; },
        [](bool value) { active=value; }
    };
    return controls;
}

struct TestSurface final : CommandContext {
    const std::thread::id producer=std::this_thread::get_id();
    unsigned frames=0;
    ResetResult resetPresentation(const Presentation& settings) override {
        assert(std::this_thread::get_id()!=producer && settings.width==640);
        return active ? ResetResult::Ready : ResetResult::Lost;
    }
    void presentQueuedFrame() override {
        assert(std::this_thread::get_id()!=producer && active && race);
        assert(RayOnlyScope::active()==(frames==0 ? 2 : 0));
        ++frames;
    }
};
}

void checkProducer() {
    using namespace fo2render;
    using Queue=fo2guest::SessionQueue;
    const auto& controls=backendControls();
    assert(!controls.diagnosticMark && !controls.toggleSSR && !controls.beginRaceBenchmark);
    assert(!previewScene(TraceScene{}, "unused"));
    publishRaceVisibility(false);
    assert(!race && changes==0);
    publishRaceVisibility(true);
    publishRaceVisibility(true);
    publishRaceVisibility(false);
    assert(race && changes==1);

    TestSurface surface;
    Queue::start();
    assert(Queue::attach(&surface));
    tag=2;
    Queue::present();
    tag=0;
    Queue::present();
    Queue::execute([&] {
        assert(surface.frames==2 && !RayOnlyScope::active());
        RayOnlyScope invalid(3);
        assert(!RayOnlyScope::active());
    });
    for (bool enabled : {false,true}) {
        controls.setAppActive(enabled);
        Queue::execute([&] {
            auto result=resetPresentation(Queue::current(),Presentation{640,480,0,false,0});
            assert(result==(enabled ? ResetResult::Ready : ResetResult::Lost));
        });
    }
    Queue::detach();
    Queue::stop();
    controls.setRaceActive(false);
    assert(!race && changes==2 && !Queue::running());
}
