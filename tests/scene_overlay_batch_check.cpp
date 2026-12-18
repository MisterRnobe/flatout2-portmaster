#include "../runtime/scene/overlay_batch.h"
#include <cassert>

int main() {
    using Batch=fo2scene::OverlayBatch;
    const auto quad=Batch::expand({0x80000000,2,3,4,5,6,7,8,0xff00ff00});
    constexpr unsigned z=0x3f800000, color=0xff00ff00;
    const Batch::Quad expected={0x80000000,2,z,color,5,6, 3,2,z,color,7,6,
                                3,4,z,color,7,8, 0x80000000,4,z,color,5,8};
    assert(quad==expected);
    Batch batch;
    unsigned submitted=0;
    auto submit=[&](const Batch::Quad* data,unsigned count) {
        assert(count==(submitted ? 1 : 256));
        for (unsigned i=0;i<count;++i) {
            assert(data[i][0]==submitted+i);
            assert(data[i][23]==8);
        }
        submitted+=count;
        return true;
    };
    assert(batch.flush(submit) && !submitted);
    auto raw=quad;
    for (unsigned i=0;i<256;++i) {
        raw[0]=i;
        assert(batch.append(raw,submit));
    }
    assert(batch.count==256 && !submitted);
    raw[0]=256;
    auto decline=[](const Batch::Quad*,unsigned){return false;};
    assert(!batch.append(raw,decline) && batch.count==256);
    assert(batch.append(raw,submit) && batch.count==1 && submitted==256);
    assert(!batch.flush(decline) && batch.count==1);
    assert(batch.flush(submit) && !batch.count && submitted==257);
    assert(batch.flush(submit) && submitted==257);
}
