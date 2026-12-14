#include "../runtime/guest/material_binding.h"
#include <cassert>
#include <cstring>

int main() {
    unsigned char bytes[1024]{};
    unsigned records=0;
    auto read=[&](uint32_t a,void* out,size_t n) {
        if (a>=sizeof bytes || n>sizeof bytes-a) return false;
        if (n==32) ++records;
        std::memcpy(out,bytes+a,n);
        return true;
    };
    auto put=[&](unsigned a,uint32_t v) { std::memcpy(bytes+a,&v,4); };
    fo2guest::LinkedMaterial m;
    m.effect.pass.slots[2].parameter=0;
    m.effect.pass.slots[2].clampAxes=1;
    auto instance=m.effect.bind({11,0,0,0});
    constexpr unsigned e=32,p=256,a=512;
    put(a+8,0x09000000); put(a+16,0x02810001); put(a+20,2); put(a+26,77);
    put(a+40,0x03000001); put(a+48,0x01810001); put(a+52,2);
    assert(m.prepare(instance,7,p,a,a+64,read) && records==2);
    assert(m.resolve(instance,7,a,0xffff,read).args[2]==11);
    instance=m.effect.bind({});
    put(a+26,85);
    assert(m.prepare(instance,7,p,a,a+64,read) && records==2);
    auto field=m.resolve(instance,7,a,0xffff,read);
    assert(field.method==65 && !field.args[2] && field.binding==85);
    assert(m.resolve(instance,7,a+32,0xffff,read).method==69);
    assert(!m.resolve(instance,7,a+64,0xffff,read).method);
    assert(!m.resolve(instance,7,a,0,read).method);
    assert(!m.prepare(instance,7,p,a,a+33,read));
    assert(!m.prepare(instance,7,p,a,a+32*32,read));
    assert(m.prepare(instance,7,p+1,a,a+32,read) && records==3);

    put(e+8,7); put(e+0x34,13); put(p+8,a); put(p+12,6);
    put(p+0x3e,1); put(p+0x56,1);
    put(a+4,700); put(700,13); put(a+26,800); put(804,99);
    auto stage=[&] { return fo2guest::materialStage(m.effect,e,p,read); };
    auto vs=stage();
    assert(vs.method==92 && vs.binding==800 && vs.args[1]==99);
    put(p+12,2); put(804,0);
    assert(stage().method==107 && m.effect.pixel.linked && !m.effect.pixel.program);
    put(804,101); put(700,14);
    assert(!stage().method && !m.effect.pixel.program);
    put(700,12);
    assert(stage().args[1]==101 && m.effect.vertex.program==99);
    put(p+12,10); assert(!stage().method);
    put(p+12,2); put(p+0x56,2); assert(!stage().method);
    put(p+0x56,1); put(p+0x3e,2); assert(!stage().method);
    put(p+0x3e,1); put(e+0x28,1); assert(!stage().method);
    put(e+0x28,0); put(a+26,UINT32_MAX); assert(!stage().method);
}
