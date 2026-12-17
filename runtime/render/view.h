#pragma once
#include <cstdint>

namespace fo2render {
struct Viewport {
    uint32_t x=0,y=0,width=0,height=0;
    float minDepth=0,maxDepth=1;
};
struct Scissor { int32_t left=0,top=0,right=0,bottom=0; };
}
