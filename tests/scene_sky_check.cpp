#include "../runtime/scene/sky.h"
#include <cassert>
using namespace fo2scene;
int main() {
    Lighting light{{0,1,0},{1,1,1},{},true};
    Matrix camera=identity,p=identity;
    camera[12]=500;
    p[0]=2; p[5]=4; p[15]=0;
    for (float sign:{-1.f,1.f}) {
        p[11]=sign;
        auto s=skyView(camera,p,light);
        assert(s.sun[3]==1 && s.sun[1]==1 && s.radiance[0]==1);
        assert(s.center[0]==0 && s.center[2]==1);
        assert(s.right[0]==.5f && s.up[1]==.25f);
        p[8]=.5f;
        assert(skyView(camera,p,light).center[0]==-.25f*sign);
        p[8]=0;
    }
    camera[0]=0; camera[2]=-1; camera[8]=1; camera[10]=0;
    auto s=skyView(camera,p,light);
    assert(s.center[0]==1 && s.right[2]==-.5f);
    p[14]=-.1f;
    camera[13]=92;
    light.ground=68;
    auto air=skyView(camera,p,light);
    assert(air.air[0]==1 && air.air[2]>0 && air.air[3]>0);
    assert(air.horizon[2]>air.horizon[0]);
    camera[13]+=48;
    light.ground+=48;
    assert(air.air==skyView(camera,p,light).air);
    assert(skyView(camera,p,light,2).air[2]==2*air.air[2]);
    assert(!skyView(camera,p,light,0).air[2]);
    assert(!skyView(camera,p,light,-1).air[2]);
    assert(!skyView(camera,identity,light).sun[3]);
    assert(!skyView(camera,p,{}).sun[3]);
}
