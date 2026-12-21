#include "../runtime/host/frame_stats.h"
#include "../runtime/host/thread_stats.h"
#include "../runtime/render/host_window.h"
#include <cassert>
#include <future>
#include <thread>

int main() {
    using namespace fo2host;
    assert(!nfsIsGameThread());
    assert(fo2render::presentedFrames() == 0);
    noteGameThread();
    noteGameThread();
    assert(nfsIsGameThread());
    assert(fo2render::presentedFrames() == 0);

    // Keep the original producer alive through teardown and a second session.
    std::promise<void> restarted, finish;
    auto done = finish.get_future();
    std::thread second([&] {
        assert(!nfsIsGameThread());
        noteGameThread();
        assert(!nfsIsGameThread());
        clearGameThread();
        noteGameThread();
        assert(nfsIsGameThread());
        std::thread worker([] {
            assert(!nfsIsGameThread());
            for (int i = 0; i < 14; ++i) nfsWaitAdd(i, 100 + i);
            nfsCsWait(0x1234, 17);
            assert(publishFrame() == 1);
        });
        worker.join();
        restarted.set_value();
        done.wait();
        assert(!nfsIsGameThread());
    });
    restarted.get_future().wait();
    assert(!nfsIsGameThread());
    noteGameThread();
    assert(!nfsIsGameThread());
    assert(fo2render::presentedFrames() == 1);
    clearGameThread();
    finish.set_value();
    second.join();

    nfsWaitAdd(-1, 200);
    nfsWaitAdd(14, 300);
    for (int i = 0; i < 14; ++i) {
        nfsWaitAdd(i, 1);
        assert(waitTotal(i) == unsigned(101 + i + (i == 1 ? 17 : 0)));
    }
    assert(!waitTotal(-1) && !waitTotal(14));
    noteGameThread();
    assert(nfsIsGameThread());
    clearGameThread();

    assert(fpsVisible());
    assert(!toggleFps() && !fpsVisible());
    assert(toggleFps() && fpsVisible());
    assert(!derbyBenchmarkActive());
    requestDerbyBenchmark();
    std::thread presenter([] {
        assert(derbyBenchmarkActive());
        assert(publishFrame() == 2);
        finishDerbyBenchmark();
    });
    presenter.join();
    assert(!derbyBenchmarkActive());
    assert(fo2render::presentedFrames() == 2);
}
