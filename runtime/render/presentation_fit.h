#pragma once
#include <algorithm>
#include <cstdint>
namespace fo2render {
struct PresentationRect {uint32_t x=0,y=0,width=0,height=0;};
inline PresentationRect fitPresentation(uint32_t sourceWidth,uint32_t sourceHeight,uint32_t targetWidth,uint32_t targetHeight){
    if(!sourceWidth||!sourceHeight||!targetWidth||!targetHeight)return {};
    uint32_t width=targetWidth,height=targetHeight;
    if(uint64_t(targetWidth)*sourceHeight>uint64_t(targetHeight)*sourceWidth)
        width=std::max(1u,uint32_t(uint64_t(targetHeight)*sourceWidth/sourceHeight));
    else height=std::max(1u,uint32_t(uint64_t(targetWidth)*sourceHeight/sourceWidth));
    return {(targetWidth-width)/2,(targetHeight-height)/2,width,height};
}
}
