#include "../runtime/guest/scene_shadows.h"
#include <cassert>
#include <cstring>

int main() {
    using namespace fo2scene;
    Lighting light;
    light.valid=true;
    light.toSun={0,1,0};
    Matrix camera=identity;
    camera[13]=10;
    auto matrix=sunProjection(camera,light);
    assert(matrix[6]<0 && matrix[6]*10+matrix[14]==.5f);
    assert(matrix[8]!=0 && matrix[1]!=0);
    camera[12]=.001f;
    assert(matrix==sunProjection(camera,light));
    camera[12]=1;
    assert(matrix!=sunProjection(camera,light));
    uint32_t mem[1024]{};
    auto read=[&](uint32_t a,void* out,size_t n) {
        if (uint64_t(a)+n>sizeof mem) return false;
        std::memcpy(out,reinterpret_cast<char*>(mem)+a,n);
        return true;
    };
    auto gather=[&]{return fo2guest::shadowView(read,64,camera,light);};
    assert(!gather());
    mem[16]=512; mem[17]=528;
    mem[128]=768;
    auto mesh=mem+192;
    mesh[0]=1024; mesh[4]=12; mesh[5]=4; mesh[6]=(1<<16)|3;
    mesh[7]=3; mesh[11]=2048; mesh[12]=3072;
    uint16_t indices[]={0,1,2};
    std::memcpy(mem+768,indices,sizeof indices);
    auto view=gather();
    assert(view && view->items.size()==1);
    mem[512]=1;
    assert(view->items[0].vertices()[0]==0 && gather()->items[0].vertices()[0]==1);
    mem[256+5]=1;
    assert(!gather());
    mem[256+5]=0;
    mem[768]=9;
    assert(!gather());
    assert(!fo2guest::shadowView(read,UINT32_MAX,camera,light));
}
