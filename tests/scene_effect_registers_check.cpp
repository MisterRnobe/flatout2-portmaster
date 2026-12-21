#include "../runtime/guest/group_register_check.h"
#include <cassert>

int main() {
    using Bank=fo2guest::EffectRegisters;
    const Bank::Matrix world={1,2,3,0, 0,1,0,0, 0,0,1,0, 4,5,6,1};
    const Bank::Matrix view={2,0,0,0, 0,3,0,0, 0,0,4,0, 10,20,30,1};
    const Bank::Matrix projection={1,0,0,0, 0,1,0,0, 0,0,2,1, 0,0,1,0};
    const float vectors[]={1,2,3,99,4,5,6,98};
    auto read=[&](uint32_t a,void* out,size_t n) {
        const void* src=nullptr;
        switch (a) {
        case 0x8e5e80: src=world.data(); break;
        case 0x8e5f00: src=view.data(); break;
        case 0x8e5f40: src=projection.data(); break;
        case 0x8e5ef0: src=vectors+4; break;
        case 0x8e5ee0: case 0x8e5710: src=vectors; break;
        default: return false;
        }
        std::memcpy(out,src,n);
        return true;
    };
    Bank b;
    assert(b.prepare(1024,read));
    assert(b.first==0 && b.count==10 && b.address==1024 && b.dx==1024);
    const float expected[]={2,0,0,18, 6,3,0,35, 24,0,8,109, 12,0,4,54,
                            1,0,0,4, 2,1,0,5, 3,0,1,6, 0,0,0,1,
                            4,5,6,0, 1,2,3,0};
    assert(!std::memcmp(expected,b.data.data(),sizeof expected));
    assert(b.prepareTransforms(read) && fo2guest::checkGroupRows(b,read));
    for (auto& f:b.data) {
        const float saved=f;
        f+=1;
        assert(!fo2guest::checkGroupRows(b,read));
        f=saved;
    }
    assert(!b.prepare(UINT32_MAX-128,read));
    assert(!b.prepare(1024,[](uint32_t,void*,size_t){return false;}));
    assert(b.prepare(0,read) && b.first==22 && b.count==1 && b.address==0x8e58d0);
    assert(!std::memcmp(vectors,b.data.data(),16) && b.dx==0x40400000);
    assert(fo2guest::checkGroupRows(b,read));
    ++b.first;
    assert(!fo2guest::checkGroupRows(b,read));
    // A queued Stunt snapshot survives reuse of the guest stack.
    auto rows=world;
    auto readRows=[&](uint32_t a,void* out,size_t n) {
        if (a!=0x1010 || n!=64) return false;
        std::memcpy(out,rows.data(),n);
        return true;
    };
    assert(b.prepareStunt(0x1000,readRows));
    rows.fill(0);
    assert(b.source==Bank::Source::Stunt && b.first==80 && b.count==4);
    assert(b.address==0x1010 && b.dx==b.address);
    assert(!std::memcmp(b.data.data(),world.data(),64));
    assert(!b.prepareStunt(0x2000,readRows));
    assert(!b.prepareStunt(UINT32_MAX-0x4e,[](uint32_t,void*,size_t){assert(false);return true;}));
    assert(b.prepare(0,read) && b.source==Bank::Source::Vector);
    // Rounding the affine result before adding the camera translation matters.
    auto a=world,v=view;
    a[12]=16777216; a[13]=1; v[0]=1; v[4]=1; v[12]=-16777216;
    Bank::transforms(a,v,projection,vectors,b.data.data());
    assert(b.data[3]==0);
}
