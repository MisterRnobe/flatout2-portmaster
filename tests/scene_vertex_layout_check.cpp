#include "../runtime/render/draw_state.h"
#include <cassert>

int main() {
    using namespace fo2render;
    using S=VertexSemantic;
    DrawState state;
    auto& layout=state.layout;
    layout.fields={{0,0,Element::Float3,S::Position},
                   {0,12,Element::Float2,S::TexCoord},
                   {0,20,Element::Float2,S::TexCoord,1}};
    assert(layout.matches(0,0,Element::Float3,S::Position));
    assert(!layout.matches(0,0,Element::Float3,S::Normal));
    assert(!layout.matches(0,0,Element::Float4,S::Position));
    assert(!layout.matches(1,16,Element::Float2,S::TexCoord));
    assert(!layout.matches(2,20,Element::Float2,S::TexCoord));
    assert(layout.matches(2,20,Element::Float2,S::TexCoord,1));
    assert(!layout.matches(3,0,Element::Float3,S::Position));
    auto saved=layout;
    layout.fields[0].stream=1;
    assert(!layout.matches(0,0,Element::Float3,S::Position));
    layout.fields[0].stream=0;
    layout.fields[0].supported=false;
    assert(!layout.matches(0,0,Element::Float3,S::Position));
    assert(saved.matches(0,0,Element::Float3,S::Position));
    state={};
    assert(layout.size()==0);
}
