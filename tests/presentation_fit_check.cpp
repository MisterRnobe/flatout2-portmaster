#include "../runtime/render/presentation_fit.h"
#include <cassert>
#include <cstdio>
int main(){
    using fo2render::fitPresentation;
    auto wide=fitPresentation(960,540,2532,1170);
    assert(wide.x==226&&wide.y==0&&wide.width==2080&&wide.height==1170);
    auto tall=fitPresentation(960,540,1920,1440);
    assert(tall.x==0&&tall.y==180&&tall.width==1920&&tall.height==1080);
    auto same=fitPresentation(960,540,1920,1080);
    assert(!same.x&&!same.y&&same.width==1920&&same.height==1080);
    assert(!fitPresentation(0,540,1920,1080).width);
    auto extreme=fitPresentation(0xffffffff,1,1,0xffffffff);
    assert(extreme.width==1&&extreme.height==1);
    std::puts("PASS: iPhone-wide fit, letterboxing, matching aspect, zero sizes and overflow-safe extreme sizes");
}
