#include "../runtime/render/geometry_storage.h"
#include "../runtime/render/particle_strip.h"
#include "../runtime/scene/live.h"
#include <cassert>
#include <random>

int main() {
    using namespace fo2render;
    std::mt19937 rng(16);
    GeometryStorage storage(257,0,true);
    fo2scene::Resources registry;
    Bytes expected(storage.size),guest(storage.size),input(storage.size);
    WrittenRange written;
    fo2scene::Snapshot pinned;
    Bytes frozen;
    for (unsigned i=0;i<5000;++i) {
        const auto start=rng()%(storage.size+1);
        const auto size=rng()%(storage.size-start+1);
        const bool replace=(rng()%3)==0;
        if (replace) {
            std::fill(expected.begin(),expected.end(),0);
            written.discard(guest.data());
        }
        assert(guest==expected);
        written.include(start,size);
        std::fill_n(input.begin(),size,uint8_t(i));
        std::copy_n(input.begin(),size,expected.begin()+start);
        std::copy_n(input.begin(),size,guest.begin()+start);
        assert(storage.upload(start,input.data(),size,replace));
        auto current=registry.upload(1,false,storage.size,start,input.data(),size,replace,true);
        assert(current && current->bytes==expected && storage.data->bytes==expected);
        if (pinned) assert(pinned->bytes==frozen);
        if (i%13==0) { pinned=current; frozen=expected; }
    }

    // Compare the deferred particle copy with the original in-place operation.
    for (unsigned i=0;i<512;++i) {
        Bytes source(24*16);
        for (size_t j=0;j<16;++j) {
            float x=i==0 ? 1.f : float(rng()%12);
            std::memcpy(source.data()+24*j,&x,4);
        }
        Bytes original=source, reference=source, output;
        const auto repaired=repairParticleStrip(reference.data(),16);
        unsigned copies=0;
        auto changed=repairParticleStrip(source.data(),16,4,[&] {
            ++copies;
            output=source;
            return output.data();
        });
        assert(changed==repaired && copies==unsigned(changed!=0));
        assert(source==original && (changed ? output : source)==reference);
    }
}
