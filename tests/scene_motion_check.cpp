#include "../runtime/scene/motion.h"
#include "../runtime/render/commands.h"
#include <cassert>
using namespace fo2scene;

int main() {
    MotionView view{identity,identity,1280,720,5};
    view.projection[11]=1;
    view.projection[14]=-.1f;
    view.projection[15]=0;
    auto next=view;
    ++next.frame;
    next.camera[12]=.3f;
    assert(consecutive(view,next));
    next.camera[12]=50;
    assert(!consecutive(view,next));
    next.camera=identity;
    next.camera[10]=-1;
    assert(!consecutive(view,next));
    next.camera=identity;
    next.width=640;
    assert(!consecutive(view,next));
    next.width=view.width;
    next.frame++;
    assert(!consecutive(view,next));

    Item part{};
    auto& m=part.mesh;
    m.vertices=3;m.triangles=1;m.stride=12;m.world=identity;
    m.updatedVertices.resize(36);
    m.updatedIndices={0,0,1,0,2,0};
    part.motionKey=1;
    assert(part.valid());
    MotionHistory h;
    auto first=std::make_shared<fo2render::Image>();
    auto replacement=std::make_shared<fo2render::Image>();
    h.begin(view);
    assert(!h.record(part,first));
    auto wheel=part;
    wheel.motionKey=2;
    wheel.mesh.world[0]=0;
    assert(!h.record(wheel,first));
    ++view.frame;
    h.begin(view);
    m.world[12]=.4f;
    float x=1;
    std::memcpy(m.updatedVertices.data(),&x,sizeof x);
    auto previous=h.record(part,first);
    assert(previous && previous->world[12]==0 && previous->vertex->bytes[3]==0);
    assert(previous->positionsChanged(part));
    assert(!previous->positionsChanged(wheel));
    wheel.mesh.world[0]=1;
    assert(h.record(wheel,first)->world[0]==0);
    assert(!h.record(wheel,first) && h.now.at(2).ambiguous);
    ++view.frame;
    h.begin(view);
    assert(!h.record(wheel,first));
    std::swap(m.updatedIndices[0],m.updatedIndices[2]);
    assert(!h.record(part,first));
    ++view.frame;
    h.begin(view);
    std::weak_ptr<fo2render::Image> released=first;
    first.reset();
    assert(released.expired());
    assert(!h.record(part,replacement));
    view.frame+=2;
    h.begin(view);
    assert(!h.record(part,replacement));
}
