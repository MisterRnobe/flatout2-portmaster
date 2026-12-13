#include "../runtime/scene/post_gate.h"
#include <cassert>

int main() {
    using namespace fo2scene;
    assert(postEnabled(nullptr,"1",nullptr,nullptr));
    assert(!postEnabled("0","1",nullptr,nullptr));
    assert(!postEnabled(nullptr,nullptr,nullptr,nullptr));
    assert(!postEnabled(nullptr,"1","0",nullptr));
    assert(!postEnabled(nullptr,"1",nullptr,"mask"));
    PostGate gate;
    assert(!gate.claim(true));
    gate.scheduled=true;
    assert(!gate.claim(false));
    assert(gate.claim(true));
    assert(!gate.claim(true));
    assert(gate.missed());
    gate.seeded=true;
    assert(!gate.missed());
    gate={};
    assert(!gate.claim(true));
    gate.seeded=gate.scheduled=true;
    assert(gate.claim(true) && !gate.missed());
}
