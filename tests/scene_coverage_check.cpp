#include "../runtime/scene/coverage.h"
#include <cassert>

int main() {
    using namespace fo2scene::coverage;
    assert(triangles(true,false,7,3)==6);
    assert(triangles(false,true,1,1)==0);
    assert(triangles(false,true,8,2)==12);
    assert(triangles(false,false,9,3)==0);
    assert(triangles(false,true,UINT32_MAX,2)==8589934586ULL);
    assert(share(0,0)==0 && share(1,4)==25);
    Window w;
    w.renderer.record(122);
    w.recordLegacy(3,true,false,true,true);
    w.recordLegacy(4,false,false,true,true);
    w.recordLegacy(5,false,true,true,true);
    w.recordLegacy(6,false,true,false,true);
    w.recordLegacy(7,false,true,false,false);
    assert(w.legacy.draws==5 && w.legacy.triangles==25);
    assert(w.driver.triangles==3 && w.noDepth.triangles==4 && w.blended.triangles==5);
    assert(w.tested.triangles==6 && w.opaque.triangles==7);
    w.recordProgram(3,1,2,32,7,"blend");
    w.recordProgram(8,1,2,32,7,"blend");
    w.recordProgram(4,1,2,32,3,"opaque");
    w.recordProgram(1,1,2,36,7,"blend");
    assert(w.programs.size()==3);
    auto group=w.programs.at({{1,2,32,7},"blend"});
    assert(group.draws==2 && group.triangles==11);
    w.present(false);
    assert(w.programs.empty());
    assert(!w.frames && !w.legacy.draws && !w.renderer.draws);
    w.recordNative(80,false);
    w.recordNative(40,true);
    assert(w.native.draws==2 && w.terrain.draws==1 && w.terrain.triangles==40);
    for (int i=0;i<119;++i) w.present(true);
    assert(w.frames==119 && w.native.triangles==120);
    w.present(true);
    assert(!w.frames && !w.native.triangles && !w.terrain.draws);
}
