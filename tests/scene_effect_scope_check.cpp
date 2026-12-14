#include "../runtime/guest/effect_scope.h"
#include "../runtime/render/material_pass.h"
#include <cassert>
#include <initializer_list>

int main() {
    using Scope=fo2guest::EffectScope;
    constexpr uint32_t base=0x10000;
    auto read=[](uint32_t address){ return address-base; };
    for (auto mask:{0u,0x10u,0x20u,0x30u}) {
        auto begin=Scope::decode(base,mask|8,false,read);
        auto end=Scope::decode(base,mask|8,true,read);
        assert(begin.count==1u+2*bool(mask&16)+2*bool(mask&32));
        assert(begin.count==end.count && !begin.restore && end.restore);
        assert(end.handles[0]==0x98);
        if (mask&16) assert(begin.handles[0]==0xa4 && begin.handles[1]==0xa8);
        if (mask&32) assert(end.handles[1]==0xa0 && end.handles[2]==0x9c);
        for (unsigned i=0;i<begin.count;++i)
            assert(begin.handles[i]==end.handles[end.count-1-i]);
    }
    auto unexpected=[](uint32_t)->uint32_t{ assert(false);return 0; };
    assert(!Scope::decode(base,0x30,false,unexpected).count);
    assert(!Scope::decode(0,8,true,unexpected).count);
    assert(!Scope::decode(UINT32_MAX-0xa8,8,true,unexpected).count);
    assert(!Scope::decode(base,0x38,false,[](uint32_t){return 1u;}).count);
    for (auto missing:{0x98u,0x9cu,0xa0u,0xa4u,0xa8u}) {
        auto partial=[&](uint32_t address) { return read(address)==missing ? 0u : read(address); };
        assert(!Scope::decode(base,0x38,false,partial).count);
        assert(!Scope::decode(base,0x38,true,partial).count);
    }

    using F=fo2render::StateField;
    fo2render::MaterialPass pass{};
    const float color[]={1,2,3,4};
    assert(!pass.append({F::PixelFloat,255,0,2,nullptr,color}));
    assert(!pass.append({F::VertexFloat,0,0,1}));
    assert(!pass.append({F::ColorTarget}));
    assert(!pass.append({F::Texture,16}));
    assert(!pass.append({F::Sampler,0,16}));
    assert(!pass.count);
    assert(pass.append({F::PixelFloat,1,0,1,nullptr,color}));
    for (unsigned i=1;i<pass.fields.size();++i)
        assert(pass.append({F::Raster,0,1,i}));
    assert(!pass.append({F::VertexProgram}));
    assert(pass.fields[0].data==color && pass.fields.back().value==15);
}
