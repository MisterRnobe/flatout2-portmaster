#include "../runtime/scene/post_gate.h"
#include <cassert>

int main() {
    using namespace fo2scene;
#ifdef FO2_COMPACT_GUEST_MEMORY
    const auto flag=std::getenv("FO2_SCENE_DIRECT_LDR");
    const auto hdr=std::getenv("FO2_SCENE_HDR");
    assert(directLDR()==(flag && flag[0]=='1' && !flag[1] && hdr && hdr[0]=='0' && !hdr[1]));
#else
    assert(!directLDR());
#endif
    assert(postEnabled(nullptr,"1",nullptr,nullptr));
    assert(!postEnabled("0","1",nullptr,nullptr));
    assert(!postEnabled(nullptr,nullptr,nullptr,nullptr));
    assert(!postEnabled(nullptr,"1","0",nullptr));
    assert(!postEnabled(nullptr,"1",nullptr,"mask"));
    PostGate gate;
    assert(!gate.claim(true));
    gate.scheduled=true;
    assert(!gate.claim(true)); // a menu frame cannot borrow a later race poll
    gate.raceVisible=true;
    assert(!gate.claim(false));
    assert(gate.claim(true));
    assert(!gate.claim(true));
    assert(gate.missed());
    assert(gate.needsGuestPost(false));
    PostGate idle;
    assert(idle.needsGuestPost(true) && !idle.needsGuestPost(false));
    PostGate recovered;
    recovered.raceVisible=recovered.scheduled=recovered.seeded=true;
    assert(!recovered.needsGuestPost(true));
    assert(recovered.claim(!recovered.needsGuestPost(true)));
    gate.seeded=true;
    assert(!gate.missed());
    gate={};
    assert(!gate.claim(true));
    gate.raceVisible=gate.seeded=gate.scheduled=true;
    assert(gate.claim(true) && !gate.missed());
}
