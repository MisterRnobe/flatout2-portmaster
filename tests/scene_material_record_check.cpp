#include "../runtime/guest/material_record.h"
#include "../runtime/render/backend.h"
#include <cassert>

int main() {
    using R=fo2guest::MaterialRecord;
    using W=R::Write;
    R r;
    r.format="Pos";
    r.technique=1;
    r.mask=1;
    r.programs.vertex={0xfffe0101,1,0xffff};
    r.programs.pixel={0xffff0101,0x1fffe,0xffff,0xffff};
    r.programs.writes={{W::Texture,0},{W::Sampler,0,5,2},{W::PixelRow,3,0,0,{1,-0.f,-2,4}}};
    const auto bytes=r.encode();
    auto decoded=R::read(bytes);
    assert(decoded.encode()==bytes && decoded.programs.textures==1 && !decoded.programs.nullVertex);
    // Texture parameters can be remapped. Rows precede the program pair,
    // including explicit unbinds, and keep their original floating-point bits.
    auto program=decoded.programs;
    program.writes.front().value=2;
    program.writes.push_back({W::VertexRow,22,0,0,{0,1,2,3}});
    using F=fo2render::StateField;
    BackendPipelineResource pixel{F::PixelProgram};
    struct Texture final : BackendTexture {
        bool uploadLevel(uint32_t,uint32_t,const fo2render::PixelUpload&) override { return false; }
        bool uploadRGBA(uint32_t,uint32_t,uint32_t,const uint8_t*,size_t) override { return false; }
        bool readLevel(uint32_t,uint32_t,void*,size_t,uint32_t) override { return false; }
    };
    fo2render::MaterialTextures bound{};
    bound[0]=std::make_shared<Texture>();
    for (bool present:{true,false}) {
        bound[2]=present ? std::make_shared<Texture>() : nullptr;
        unsigned n=0;
        program.emit(bound,{nullptr,&pixel},[&](const fo2render::StateUpdate& u) {
            if (u.field!=F::PixelProgram && u.field!=F::Texture) assert(!u.resource);
            switch (n++) {
            case 0: assert(u.field==F::Texture && u.slot==0 && u.resource==bound[2].get());break;
            case 1: assert(u.field==F::Sampler && !u.slot && u.key==5 && u.value==2);break;
            case 2: assert(u.field==F::PixelFloat && u.slot==3 && u.value==1);
                    assert(!std::memcmp(u.data,r.programs.writes[2].row.data(),16));break;
            case 3: assert(u.field==F::VertexFloat && u.slot==22 && u.value==1);
                    assert(!std::memcmp(u.data,program.writes[3].row.data(),16));break;
            case 4: assert(u.field==F::VertexProgram);break;
            case 5: assert(u.field==F::PixelProgram && u.resource==&pixel);break;
            default: assert(false);
            }
        });
        assert(n==6);
    }
    for (size_t i=0;i<bytes.size();++i)
        assert(!R::read({bytes.begin(),bytes.begin()+i}).programs);
    auto invalid=bytes;
    invalid.push_back(0);
    assert(!R::read(invalid).programs);
    for (auto i:{0,1,2,3,4,8,15,16,17,18,19,20,21,22,23,24,25,26}) {
        invalid=bytes;
        invalid[i]=0xff;
        assert(!R::read(invalid).programs);
    }
    invalid=bytes;
    invalid[12]=0;
    assert(!R::read(invalid).programs);
    invalid=bytes;
    invalid[bytes.size()-10]=2; // Comment consumes the end token.
    assert(!R::read(invalid).programs);
    invalid=bytes;
    invalid[29]=0x80;invalid[30]=0x7f; // Infinite constant.
    assert(!R::read(invalid).programs);
    r.programs.vertex.clear();
    r.programs.nullVertex=true;
    assert(R::read(r.encode()).programs.nullVertex);
}
