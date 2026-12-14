#include "../runtime/guest/effect_pass.h"
#include <cassert>
#include <cstring>
#include <initializer_list>

int main() {
    uint8_t bytes[2048]{};
    auto valid=[&](uint32_t a,size_t n) { return a && a<sizeof bytes && n<=sizeof bytes-a; };
    auto read=[&](uint32_t a,void* out,size_t n) {
        if (!valid(a,n)) return false;
        std::memcpy(out,bytes+a,n);
        return true;
    };
    auto put=[&](unsigned a,uint32_t v) { std::memcpy(bytes+a,&v,4); };
    constexpr unsigned e=128,p=512,child=640;
    auto decode=[&](unsigned pass) { return fo2guest::EffectPass::decode(e,pass,read,valid); };
    put(e+8,17); put(e+0x58,4); put(e+0x34,9); put(e+0x60,1024); put(1024,30);
    put(p+16,12); put(p+8,1152); put(p+0x3e,3);
    auto outer=decode(p);
    assert(outer.device==17 && !outer.shader && outer.first==1152 && outer.end==1248);
    assert(outer.parent==9 && outer.threshold==12 && outer.current==30);
    // Each interruption consumes just its own entry. Resume without
    // replaying the prefix, even if a nested call has its own cursor.
    constexpr uint64_t setter=0x1122334455667788ull;
    for (uint64_t stop : {uint64_t(0),uint64_t(1),uint64_t(2),uint64_t(child)<<32}) {
        auto cursor=outer.first;
        unsigned calls=0;
        auto submit=[&](uint32_t a) {
            assert(a==outer.first+32*calls);
            ++calls;
            return calls==2 ? stop : setter;
        };
        assert(outer.run(cursor,outer.end,submit)==stop);
        assert(cursor==outer.first+64 && calls==2);
        assert(outer.run(cursor,outer.end,submit)==setter);
        assert(cursor==outer.end && calls==3);
        assert(!outer.run(cursor,outer.end,submit) && calls==3);
    }
    put(e+0x34,outer.threshold); put(p+16,outer.current);
    put(child+12,6); put(child+16,24); put(child+0x3e,UINT16_MAX);
    auto inner=decode(child);
    assert(inner.shader && inner.parent==outer.threshold && inner.threshold==24 && inner.current==30);
    assert(inner.first==0 && inner.end==0 && outer.parent==9);
    put(e+0x34,outer.parent);
    assert(decode(p).threshold==30);
    put(p+8,UINT32_MAX-31); assert(!decode(p).device);
    put(p+8,2016); assert(!decode(p).device);
    put(p+8,0); assert(!decode(p).device);
    put(p+0x3e,0); assert(decode(p).device==17 && decode(p).end==0);
    put(e+0x58,2); assert(!decode(child).device);
    put(e+0x58,4); put(e+0x60,0); assert(!decode(child).device);
    assert(!decode(UINT32_MAX-8).device);
}
