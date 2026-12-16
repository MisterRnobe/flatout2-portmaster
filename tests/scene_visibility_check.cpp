#include "../runtime/scene/visibility.h"
#include <cassert>
#include <random>

using namespace fo2scene;

int main() {
    Visibility view;
    auto p=identity;
    p[11]=1;
    p[14]=-.1f;
    p[15]=0;
    view.reset(identity,p);
    Bounds box{{-1,-1,-1},{1,1,1}};
    auto world=identity;
    world[14]=-5;
    assert(!view.intersects(box,world));
    Item caster{};
    caster.mesh.world=world;
    caster.staticBox=box;
    caster.bounded=true;
    Lighting light;
    light.toSun={0,0,-1};
    assert(view.caster(caster,sunProjection(identity,light)));
    light.toSun={0,0,1};
    assert(!view.caster(caster,sunProjection(identity,light)));
    caster.bounded=false;
    assert(view.caster(caster,sunProjection(identity,light)));
    // A ray entering the horizontal field after leaving the vertical
    // field cannot hit a visible receiver.
    world[12]=16; world[14]=4;
    float diagonal[]={.70710678f,-.70710678f,0};
    assert(!view.intersects(box,world,diagonal));
    world[12]=4.3f;
    float vertical[]={0,1,0};
    assert(view.intersects(Bounds{},world,vertical)); // PCF guard
    world[12]=6.f;
    assert(!view.intersects(Bounds{},world,vertical));

    Item item{};
    auto& m=item.mesh;
    m.world=world; m.stride=12; m.vertices=3;
    m.updatedVertices.resize(36);
    assert(!view.visible(item));
    // The first point stays outside, but a deformed vertex enters view.
    float x=-3;
    std::memcpy(m.updatedVertices.data()+24,&x,4);
    assert(view.visible(item));
    view.reset(identity,identity);
    assert(view.visible(item));
    assert(view.intersects(box,world));

    // Construct visible receivers, then move toward the light to obtain
    // possible casters. Include both depth signs and asymmetric cameras.
    std::mt19937 rng(138);
    std::uniform_real_distribution<float> unit(-1.f,1.f);
    for (unsigned i=0;i<10000;++i) {
        float angle=3*unit(rng),s=std::sin(angle),c=std::cos(angle);
        Matrix camera{c,0,s,0, 0,1,0,0, -s,0,c,0, 50*unit(rng),3,50*unit(rng),1};
        p[11]=i%2 ? 1.f : -1.f;
        p[10]=p[11];
        p[8]=unit(rng)*.4f; p[9]=unit(rng)*.4f;
        p[0]=1.7f; p[5]=2;
        view.reset(camera,p);
        float z=1+30*(1+unit(rng));
        float dx=(unit(rng)-p[8]*p[11])*z/p[0];
        float dy=(unit(rng)-p[9]*p[11])*z/p[5];
        Matrix w{1,0,1,0, 0,2,0,0, -1,0,1,0, 0,0,0,1};
        float a=unit(rng),b=unit(rng),h=unit(rng);
        for (unsigned j=0;j<3;++j) {
            w[12+j]=camera[12+j]+camera[j]*dx+camera[4+j]*dy+camera[8+j]*z
                    -w[j]*a-w[4+j]*b-w[8+j]*h;
        }
        assert(view.intersects(box,w));
        light.toSun={unit(rng),1,unit(rng)};
        auto& n=light.toSun;
        float length=std::sqrt(n[0]*n[0]+1+n[2]*n[2]);
        float distance=100*(1+unit(rng));
        for (unsigned j=0;j<3;++j) {
            n[j]/=length;
            w[12+j]+=distance*n[j];
        }
        caster.bounded=true;
        caster.mesh.world=w;
        assert(view.caster(caster,sunProjection(camera,light)));
    }
}
