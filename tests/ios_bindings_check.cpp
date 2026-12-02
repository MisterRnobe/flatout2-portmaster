#include "../runtime/host/ios_bindings.h"
#include <cassert>
#include <cstring>
#include <sstream>
#include <cstdio>
int main(){
    std::array<uint32_t,84> words{};words[0]=0x10002;
    for(unsigned i=0;i<20;++i)words[4+i*4]=i;
    auto bind=[&](unsigned action,unsigned key){words[5+action*4]=key;};
    bind(10,'W');bind(11,'S');bind(12,'A');bind(13,'D');bind(1,'Q');bind(5,'E');
    auto stream=[&]{return std::istringstream(std::string(reinterpret_cast<char*>(words.data()),sizeof(words)));};
    fo2ios::KeyboardBindings bindings;
    assert(bindings.scan(10,0)==0xc8);
    auto input=stream();assert(bindings.load(input));
    assert(bindings.scan(10,0)==0x11&&bindings.scan(11,0)==0x1f);
    assert(bindings.scan(12,0)==0x1e&&bindings.scan(13,0)==0x20);
    assert(bindings.scan(1,0)==0x10&&bindings.scan(5,0)==0x12);
    words[4+19*4]=10;auto duplicate=stream();assert(!bindings.load(duplicate));
    assert(bindings.scan(10,0)==0x11); // malformed input cannot partially replace valid bindings
    std::istringstream truncated("bad");assert(!bindings.load(truncated));
    assert(fo2ios::scanForVirtualKey(0x26)==0xc8&&fo2ios::scanForVirtualKey('0')==0x0b);
    assert(fo2ios::scanForVirtualKey(0xffff)==0);
    std::puts("PASS: saved WASD/action bindings, virtual-key conversion, truncated/duplicate rejection and unchanged valid state");
}
