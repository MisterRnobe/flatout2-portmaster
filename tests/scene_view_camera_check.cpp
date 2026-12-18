#include "../runtime/scene/view_camera.h"
#include <cassert>
#include <limits>

using namespace fo2scene;
static bool close(float a,float b) { return std::abs(a-b)<.0001f; }
int main() {
    ViewCamera cam;
    constexpr float fov=1.57079633f;
    ViewCamera::Lens lens{-2,2,-1,1,1,10,0};
    assert(cam.prepare(identity,lens,720,fov));
    assert(close(cam.scale,360) && cam.view==identity && cam.clip==cam.projection);
    assert(cam.projection[0]==.5f && cam.projection[5]==1 && cam.projection[11]==1);
    assert(close(cam.planes[0][3],-1) && close(cam.planes[1][3],10));
    assert(cam.planes[2][0]>0 && cam.planes[3][0]<0 && cam.planes[4][1]<0 && cam.planes[5][1]>0);
    for (unsigned i=0;i<6;++i) {
        auto& p=cam.planes[i];
        assert(close(p[0]*p[0]+p[1]*p[1]+p[2]*p[2],1));
        for (unsigned j=0;j<4;++j) assert(cam.absolute[i][j]==std::abs(p[j]));
    }
    Matrix pose{0,0,-1,0, 0,1,0,0, 1,0,0,0, 7,3,2,1};
    lens.left=-1;
    lens.top=3;
    assert(cam.prepare(pose,lens,720,fov));
    assert(cam.view[12]==2 && cam.view[13]==-3 && cam.view[14]==-7);
    assert(close(cam.projection[8],-1.f/3) && close(cam.projection[9],-.5f));
    assert(close(cam.planes[0][0],1) && close(cam.planes[0][3],-8));
    lens.orthographic=1;
    assert(cam.prepare(identity,lens,720,fov));
    assert(cam.projection[11]==0 && cam.projection[15]==1);
    assert(close(cam.projection[12],-1.f/3) && close(cam.projection[13],-.5f));
    assert(close(cam.planes[2][3],1) && close(cam.planes[3][3],2));
    assert(!cam.prepare(identity,lens,0,fov));
    assert(!cam.prepare(identity,lens,720,0));
    pose[12]=std::numeric_limits<float>::quiet_NaN();
    assert(!cam.prepare(pose,lens,720,fov));
    lens.farZ=lens.nearZ;
    assert(!cam.prepare(identity,lens,720,fov));
}
