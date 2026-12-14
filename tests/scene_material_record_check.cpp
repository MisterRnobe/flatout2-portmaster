#include "../runtime/guest/material_record.h"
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
