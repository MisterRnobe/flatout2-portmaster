#include "../runtime/scene/reflection_capture.h"
#include <cassert>
using namespace fo2scene;
int main() {
    auto camera=identity;
    camera[12]=9; camera[13]=-3; camera[14]=42;
    for (unsigned face=0;face<6;face++) {
        auto m=cubeCamera(face,camera);
        for (unsigned i=12;i<16;i++) assert(m[i]==camera[i]);
        assert(m[8+face/2]==(face%2 ? -1 : 1));
        for (unsigned i=0;i<3;i++) {
            unsigned j=(i+1)%3,k=(i+2)%3;
            assert(m[j]*m[4+k]-m[k]*m[4+j]==m[8+i]);
        }
    }
    float lo[]={9,-3,44},hi[]={10,-2,45};
    for (unsigned i=0;i<6;i++) assert(cubeVisible(i,camera,lo,hi)==(i==4));
    hi[0]=11;
    assert(cubeVisible(0,camera,lo,hi) && cubeVisible(4,camera,lo,hi));
    assert(cubeCamera(6,camera)==cubeCamera(0,camera));
    assert(cubeProjection[0]==1 && cubeProjection[5]==1 && cubeProjection[11]==1);
}
