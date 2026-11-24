#include "../runtime/render/activity_gate.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <future>
#include <thread>

int main() {
    using namespace std::chrono_literals;
    fo2render::ActivityGate gate;
    std::promise<void> entered,release;
    auto released=release.get_future();
    std::atomic<bool> submitted{false},drained{false};
    std::thread encoder([&]{auto lease=gate.enter();auto nested=gate.enter();entered.set_value();released.wait();submitted=true;});
    entered.get_future().wait();
    auto suspension=std::async(std::launch::async,[&]{gate.setActive(false,[&]{assert(submitted);auto nested=gate.enter();drained=true;});});
    assert(suspension.wait_for(30ms)==std::future_status::timeout);
    release.set_value();encoder.join();suspension.get();assert(drained);
    std::promise<void> attempted;
    auto waiting=std::async(std::launch::async,[&]{attempted.set_value();auto lease=gate.enter();return true;});
    attempted.get_future().wait();assert(waiting.wait_for(30ms)==std::future_status::timeout);
    gate.setActive(false,[]{assert(false);}); // repeated suspension does not drain twice
    gate.setActive(true,[]{assert(false);});
    assert(waiting.get());
    for(int i=0;i<100;++i){gate.setActive(false,[]{});gate.setActive(true,[]{});auto lease=gate.enter();}
    std::puts("PASS: in-flight completion, nested entries, suspend/drain ordering, blocked GPU entry and repeated resume");
}
