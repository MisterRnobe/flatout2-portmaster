#include "../runtime/scene/geometry.h"
#include <cassert>
#include <limits>
#include <cstdio>

int main() {
    using namespace fo2scene;
    using namespace fo2render;
    TraceScene scene;
    Mesh mesh{3,1,16,1,2,1,1,2,7,identity};
    mesh.world[14]=10;
    auto camera=identity;
    camera[14]=2;
    float xyz[]={-1,-1,0,0, 1,-1,0,0, 0,1,0,0};
    uint16_t indices[]={99,2,3,4};
    std::vector<uint8_t> vb(96),ib(8);
    std::memcpy(vb.data()+48,xyz,sizeof xyz);
    std::memcpy(ib.data(),indices,sizeof indices);
    assert(appendTriangles(scene,mesh,camera,vb,ib));
    auto hit=traceSceneReference(scene,TraceRay{{0,0,0,.1f},{0,0,-1,100},{255}});
    assert(hit.valid && hit.distance==8 && scene.meshIds.at(hit.primitive)==7);
    ib[6]=3;
    assert(!appendTriangles(scene,mesh,camera,vb,ib));
    ib[6]=4;
    mesh.world[14]=std::numeric_limits<float>::quiet_NaN();
    assert(!appendTriangles(scene,mesh,camera,vb,ib));
    mesh.world=identity;
    ib[6]=6;
    assert(!appendTriangles(scene,mesh,camera,vb,ib));
    mesh.start=UINT32_MAX;
    assert(!appendTriangles(scene,mesh,camera,vb,ib));
    mesh.start=1;
    mesh.base=UINT32_MAX;
    assert(!appendTriangles(scene,mesh,camera,vb,ib));
    assert(scene.indices.size()==3 && scene.positions.size()==3 && scene.meshIds.size()==1);
    std::puts("Scene geometry and ray passed");
}
