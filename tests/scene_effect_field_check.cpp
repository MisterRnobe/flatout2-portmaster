#include "../runtime/guest/effect_field.h"
#include <cassert>

int main() {
    uint8_t bytes[4096]{};
    auto valid=[&](uint32_t a,size_t n) { return a && a<sizeof bytes && n<=sizeof bytes-a; };
    auto read=[&](uint32_t a,void* out,size_t n) {
        if (!valid(a,n)) return false;
        std::memcpy(out,bytes+a,n);
        return true;
    };
    auto put=[&](unsigned a,uint32_t v) { std::memcpy(bytes+a,&v,4); };
    constexpr unsigned e=128,p=512,f=640;
    auto decode=[&](unsigned selector=65535) {
        return fo2guest::EffectField::decode(e,p,f,selector,read,valid);
    };
    put(e+8,12); put(e+0x58,4); put(e+0x34,5);
    put(f,1024); put(1024,23); put(f+8,0x01000007); put(f+16,0x80000); put(f+20,3);
    auto field=decode();
    assert(field.method==57 && field.args[1]==7 && field.args[2]==23);
    assert(field.registers(21)==(21ull<<32)+12);
    assert(!decode(0).method);
    put(f+8,0x03000004); field=decode();
    assert(field.method==69 && field.args[1]==3 && field.args[2]==4 && field.args[3]==23);
    put(f+26,1111); put(1115,45); put(f+8,0x09000000);
    assert(decode().method==65 && decode().args[2]==45 && decode().registers(21)==(3ull<<32)+21);
    put(f+8,0x0a000000);
    assert(decode().method==92 && decode().registers(21)==(1111ull<<32)+21);
    put(f+8,0x0b000000); put(1115,0);
    assert(decode().method==107 && !decode().args[1]);
    // A changed program marks the pass only after successful submission.
    put(f+16,0); put(f+4,900); put(900,6); put(p+12,0x12);
    field=decode();
    assert(field.method==107 && field.passAddress==p+12 && field.passFlags==0x13);
    assert(bytes[p+12]==0x12);
    put(f+8,0x0a000000); put(1115,45);
    assert(decode().method==92 && decode().passFlags==0x13);
    put(f+20,0xffff); assert(!decode().method);
    put(f+20,3); put(f+8,0x09000000);
    assert(decode().method==65 && !decode().passAddress);
    put(f+26,UINT32_MAX-1); assert(!decode().method);
    put(f+8,0x0c000000); put(f+16,0x90002);
    assert(decode().method==94 && decode().args[1]==3 && decode().args[3]==2);
    put(p+0x34,1); put(p+0x24,8);
    assert(decode().args[1]==0 && decode().args[2]==976 && decode().args[3]==8);
    put(f+8,0x0d000000); put(p+0x38,1); put(p+0x2c,33);
    assert(!decode().method);
    put(e+0x134,4);
    assert(decode().method==109 && decode().args[2]==1024);
    put(f,4090); assert(!decode().method);
    put(f,1024); put(f+16,2); put(f+4,900); put(900,6);
    assert(!decode().method);
    put(900,5); assert(decode().method==109);
    put(f+4,0); put(f+12,1200); put(1200+0x4a,2); put(1200+0x30,1320);
    put(1324,1400); put(1348,1420); put(1408,900); put(1428,904);
    assert(decode().method==109);
    put(904,6); assert(!decode().method);
    put(f+8,0x0e000000); put(f+26,3); put(1024,0x00020002);
    put(e+0x48,2000);
    assert(!decode().nestedPass); // A changed dependency needs full evaluation.
    put(904,1);
    assert(decode().nestedPass==2000+3*0x6c);
    put(f+26,2); assert(!decode().nestedPass); // Switching active passes.
    put(f+26,3); put(e+0x48,4000); assert(!decode().nestedPass);
    put(e+0x48,UINT32_MAX-10); assert(!decode().nestedPass);
    put(e+0x48,2000); put(1024,0); assert(!decode().nestedPass);
    put(f+8,0x0d000000); put(e+0x28,1); assert(!decode().method);
    put(e+0x28,0); put(e+0x58,2); assert(!decode().method);
}
