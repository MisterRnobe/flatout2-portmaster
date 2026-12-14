#include "../runtime/guest/material_registers.h"
#include <cassert>

int main() {
    using Bank=fo2guest::MaterialRegisters;
    const float unit=0.25f, light[12]={1,2,3,4,5,6,7,8,9,10,11,12};
    const float bias[3]={10,20,30}, tint[8]={4,8,12,16,20,24,28,32};
    uint32_t enabled=1;
    auto read=[&](uint32_t a,void* out,size_t n) {
        const void* src=nullptr;
        switch (a) {
        case Bank::vertexAddress: case Bank::pixelAddress:
            std::memset(out,0x55,n);
            return true;
        case 0x67db7c: src=&unit; break;
        case 0x8e5730: src=light; break;
        case 0x8e56f0: src=bias; break;
        case 0x8e5700: src=tint; break;
        case 0x8e5df0: src=&enabled; break;
        default: return false;
        }
        std::memcpy(out,src,n);
        return true;
    };
    Bank bank;
    constexpr uint32_t key=0x01020000;
    assert(bank.prepare(key,key,false,read,true));
    assert(!bank.lighting && !bank.tint && !bank.sendPixel && bank.cx==2);
    auto cached=bank;
    assert(bank.prepare(key,0x01030000,false,read,true));
    assert(bank.lighting && !bank.tint && !bank.sendPixel);
    const float expected[]={0.5f,1,1.5f,12,2.5f,3,3.5f,24,4.5f,5,5.5f,36};
    assert(!std::memcmp(bank.vertex.data()+4,expected,sizeof expected));
    assert(!std::memcmp(bank.vertex.data()+16,cached.vertex.data()+16,48));
    assert(bank.pixel==cached.pixel);
    assert(bank.prepare(key,0x03020000,false,read,true));
    assert(!bank.lighting && bank.tint && bank.sendPixel);
    assert(!std::memcmp(bank.vertex.data(),cached.vertex.data(),80));
    for (unsigned i=0;i<8;++i) assert(bank.vertex[20+i]==i+1);
    assert(!std::memcmp(bank.pixel.data(),bank.vertex.data()+20,16));
    auto nativeRead=[&](uint32_t a,void* out,size_t n) {
        assert(a!=Bank::pixelAddress);
        return read(a,out,n);
    };
    assert(bank.prepare(key,key,false,nativeRead,false));
    assert(bank.vertex==cached.vertex && !bank.sendPixel);
    assert(bank.prepare(key,key,true,nativeRead,false));
    assert(bank.vertex[0]==cached.vertex[0] && bank.vertex[16]==cached.vertex[16]);
    assert(!std::memcmp(bank.vertex.data()+4,expected,sizeof expected));
    assert(!std::memcmp(bank.pixel.data(),bank.vertex.data()+20,16));
    enabled=0;
    assert(bank.prepare(key,key,true,read,true));
    assert(bank.lighting && bank.tint && !bank.sendPixel && bank.pixel[2]==3);
    assert(!std::memcmp(bank.vertex.data(),cached.vertex.data(),16));
    assert(!std::memcmp(bank.vertex.data()+16,cached.vertex.data()+16,16));
    assert(bank.prepare(0,key,false,read,true));
    assert(bank.vertex[7]==10 && bank.vertex[11]==20 && bank.vertex[15]==30);
    assert(bank.vertex[27]==0 && bank.pixel[3]==0);
    assert(!bank.prepare(key,0,false,[](uint32_t,void*,size_t){return false;},true));
}
