#include "../runtime/render/geometry_storage.h"
#include "../runtime/render/sprite_draw.h"
#include "../runtime/scene/live.h"
#include <cassert>
#include <random>

static void spriteInputs() {
    using namespace fo2render;
    using S=fo2scene::Sprite;
    ResolvedObject object{};
    auto buffer=std::make_shared<Buffer>();
    buffer->bytes.resize(512u<<10);
    object.bindings.vertices[0]={buffer,true};
    object.bindings.offsets[0]=16;
    object.bindings.strides[0]=24;
    object.bindings.vertexProgram={17,8};
    object.properties.tint={1,.5f,.25f,.75f};
    object.properties.projectionMatrix[14]=1;
    object.range={0,1,3,2};
    SpriteDraw strip(S::Tinted2x,object);
    assert(strip.count==4 && strip.candidate() && strip.parameters.tint[3]==.75f);
    SpriteDraw neutral(S::Modulate,object);
    assert(neutral.parameters.tint[3]==1 && neutral.parameters.tint[1]==1);
    object={};
    // An ordered upload after capture changes the bytes, not the bindings.
    uint8_t* src=buffer->bytes.data()+16+3*24;
    float x=1;
    for (unsigned i=0;i<4;++i) std::memcpy(src+i*24,&x,4);
    unsigned calls=0;
    auto observe=[&](auto* from,size_t bytes,const Buffer* copy,size_t changed) {
        assert(from==src && bytes==96 && changed==(calls==1 ? 1u : 0u));
        assert(bool(copy)==(calls!=0));
        ++calls;
    };
    assert(!strip.repair(4,false,observe));
    std::memset(src+24,0,24);
    auto repaired=strip.repair(4,false,observe);
    assert(repaired && repaired->transient && repaired->bytes.size()==96);
    assert(!std::memcmp(src,repaired->bytes.data()+24,24) && std::memcmp(src,src+24,24));
    std::memcpy(src+24,src,24);
    assert(strip.repair(4,true,observe));
    assert(calls==3 && strip.geometry.offset==16 && strip.start==3);
    auto reject=[](auto...){ assert(false); };
    for (int i=0;i<8;++i) {
        auto bad=strip;
        switch (i) {
        case 0: bad.indexed=true; break;
        case 1: bad.dynamic=false; break;
        case 2: bad.strip=false; break;
        case 3: bad.parameters.clip[3][2]=0; break;
        case 4: bad.geometry.stride=28; break;
        case 5: bad.start=UINT32_MAX; break;
        case 6: bad.count=UINT32_MAX; break;
        case 7: bad.geometry.offset=uint32_t(buffer->bytes.size()-3*24-95); break;
        }
        assert(!bad.repair(4,true,reject));
    }
}

int main() {
    spriteInputs();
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
