#include "scene_bucket_fixture.h"
#include "../runtime/guest/scene_sort.h"
#include <cassert>
#include <cstring>

int main() {
    using namespace fo2guest;
    SceneSort plan;
    uint32_t data[1024]={};
    auto read=[&](uint32_t a,void* out,size_t n) {
        if (uint64_t(a)+n>sizeof(data) || a%4) return false;
        std::memcpy(out,data+a/4,n);
        return true;
    };
    auto add=[&](unsigned i,uint32_t m,uint32_t z,uint32_t vb,uint32_t flags) {
        auto mesh=256+64*i;
        data[mesh/4]=m;
        data[(mesh+36)/4]=vb;
        auto record=data+4+4*i;
        record[0]=mesh; record[2]=z; record[3]=flags;
    };
    add(0,1024,0,9,0);
    add(1,1280,0x80000000,3,0);
    add(2,1024,0x40000000,1,1);
    add(3,1024,0x40000000,1,2);
    add(4,1024,0x40000000,1,4);
    auto check=[&](SortOrder mode,std::initializer_list<unsigned> order) {
        assert(plan.prepare(read,16,96,mode));
        size_t i=0;
        for (auto index:order) assert(plan.entries[i++].source==index);
    };
    check(SortOrder::Depth,{2,3,4,0,1});
    assert(plan.groupEnd(0)==4);
    check(SortOrder::Material,{1,3,4,2,0});
    assert(plan.groupEnd(0)==1 && plan.groupEnd(1)==5);
    assert(!data[(1024+148)/4]);
    data[(1024+136)/4]=3;
    check(SortOrder::TwoPass,{1,2,3,4,0});
    data[1280/4]=1536;
    data[(1536+24)/4]=2;
    check(SortOrder::Material,{3,4,2,0,1});
    data[(1280+148)/4]=1;
    check(SortOrder::Material,{1,3,4,2,0});
    assert(!plan.prepare(read,16,95,SortOrder::Depth));
    BucketFixture fixture;
    for (unsigned i=0;i<5;++i) {
        SceneRecord r;
        std::memcpy(&r,data+4+4*i,16);
        fixture.add(r);
    }
    auto native=fixture.view();
    auto assets=[&](uint32_t a,void* out,size_t n){assert(a>=256);return read(a,out,n);};
    for (auto mode:{SortOrder::Depth,SortOrder::Material,SortOrder::TwoPass}) {
        assert(plan.prepare(read,16,96,mode));
        auto expected=plan.entries;
        assert(plan.prepare(assets,native,mode) && plan.entries.size()==5);
        for (size_t i=0;i<5;++i) assert(plan.entries[i].source==expected[i].source);
    }
    native.clear();
    assert(!plan.prepare(assets,native,SortOrder::Material));
    data[4]=UINT32_MAX;
    assert(!plan.prepare(read,16,96,SortOrder::Material));
}
