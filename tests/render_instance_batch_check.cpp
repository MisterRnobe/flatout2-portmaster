#include "../runtime/render/instance_batch.h"
#include <cassert>
#include <vector>

using namespace fo2render;

struct Params { unsigned value,padding[51]; };

int main() {
    // Check every pattern of culled items, including gaps at the tail.
    for (unsigned mask=0;mask<256;++mask) {
        auto visible=[&](size_t i){assert(i<8);return mask&(1u<<i);};
        for (size_t i=0;i<8;++i) {
            size_t j=nextVisible(i,8,visible);
            assert(j>i && j<=8 && (j==8 || visible(j)));
            for (size_t k=i+1;k<j;++k) assert(!visible(k));
        }
    }
    InstanceGeometry key{1,2,16,24,12,false,0};
    for (auto other: {InstanceGeometry{3,2,16,24,12,false,0},
                      InstanceGeometry{1,3,16,24,12,false,0},
                      InstanceGeometry{1,2,20,24,12,false,0},
                      InstanceGeometry{1,2,16,28,12,false,0},
                      InstanceGeometry{1,2,16,24,15,false,0},
                      InstanceGeometry{1,2,16,24,12,true,0},
                      InstanceGeometry{1,2,16,24,12,false,1}}) {
        InstanceBatch<Params> batch;
        assert(!batch.append({},true,key,&other));
        assert(batch.finish()==1);
    }
    InstanceBatch<Params> batch;
    static_assert(batch.capacity==19);
    std::vector<unsigned> values;
    for (unsigned i=0;i<42;++i) {
        if (batch.append({i,{}},true,key,i<41 ? &key : nullptr)) continue;
        auto count=batch.finish();
        assert(count==(i==41 ? 4 : 19));
        for (size_t j=0;j<count;++j) values.push_back(batch.data[j].value);
    }
    assert(values.size()==42);
    for (unsigned i=0;i<42;++i) assert(values[i]==i);
    assert(!batch.append({},false,key,&key));
    assert(batch.finish()==1);
    assert(!batch.append({},true,key,nullptr));
    assert(batch.finish()==1);
}
