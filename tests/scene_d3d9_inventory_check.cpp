#include "../runtime/guest/d3d9_inventory.h"
#include <cassert>
#include <thread>

int main() {
    using namespace fo2guest::inventory;
    Counts data;
    auto add=[&] {
        for (int i=0;i<1000;++i) data.add(Route::shortcut,2,44);
    };
    std::thread worker(add);
    add();
    worker.join();
    data.add(Route::deferred,2,44);
    data.add(Route::sync,3,19);
    data.add(Route::hud,2,57);
    data.add(Route::factory,0,0);
    assert(data.finish(false)=="[FO2 D3D9] frame=1 frontend deferred/2/44=1 sync/3/19=1 shortcut/2/44=2000 hud/2/57=1 factory/0/0=1");
    assert(data.finish(true)=="[FO2 D3D9] frame=2 race");
}
