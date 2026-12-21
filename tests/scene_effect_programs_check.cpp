#include "../runtime/guest/packed_programs.h"
#include <cassert>

int main() {
    using fo2guest::PackedPrograms;
    fo2scene::MaterialPass pass{};
    auto build=[](unsigned textures,bool sampler=false,bool shared=false,bool pixelOnly=false) {
        const unsigned parameters=shared ? 1 : textures;
        const unsigned n=3+parameters-pixelOnly;
        const unsigned assignments=textures+2;
        const unsigned stages=pixelOnly ? 1 : 2;
        std::vector<uint32_t> words(12+4*n+4*assignments);
        words[0]=0xfeff0901;
        words[2]=n; words[3]=1; words[4]=2*stages+1; words[5]=n+1+textures+stages;
        const auto technique=6+4*n;
        words[technique+2]=1; words[technique+5]=assignments;
        for (unsigned i=0;i<assignments;++i) {
            words[technique+6+4*i]=i<textures ? 164 : 146+i-textures;
            words[technique+7+4*i]=i<textures ? i : 0;
        }
        words.insert(words.end(),{n,textures+stages,n,12,0xffff0101,1,0xffff});
        if (!pixelOnly) words.insert(words.end(),{n-1,12,0xfffe0101,2,0xffff});
        words.insert(words.end(),{n-stages,4,0x736f50});
        for (unsigned id=parameters;id;--id) words.insert(words.end(),{id,0});
        for (unsigned index=assignments;index--;) {
            if (pixelOnly && index==textures) continue;
            if (index<textures)
                words.insert(words.end(),{0,0,UINT32_MAX,index,1,5,0x30786554u+(shared ? 0 : index<<24),0});
            else
                words.insert(words.end(),{0,0,UINT32_MAX,index+sampler,1,2,0x76});
        }
        if (sampler) {
            words[technique+5]++;
            words.insert(words.begin()+technique+10,{165,0,0,0});
        }
        words[1]=4;
        words.insert(words.begin()+2,pixelOnly ? 0u : 3u);
        std::vector<uint8_t> fx(words.size()*4);
        std::memcpy(fx.data(),words.data(),fx.size());
        return fx;
    };
    auto fx=build(0);
    auto decode=[&] { return PackedPrograms::decode(pass,fx); };
    auto programs=decode();
    assert(programs && programs.vertex[1]==2 && programs.pixel[1]==1);
    for (size_t i=0;i<fx.size();++i)
        assert(!PackedPrograms::decode(pass,{fx.begin(),fx.begin()+i}));
    for (auto index:{0,1,3,4,5,6,20,21,23,24,25,26,29,30,33,34,35,36,37,39,40,41,42,44,45,46}) {
        fx=build(0);
        std::memset(fx.data()+4*index,0xff,4);
        assert(!decode());
    }
    fx=build(0);fx[38*4]=0xfe;fx[38*4+1]=0xff;assert(!decode());
    fx=build(1);assert(!decode());
    pass.parameters=1;pass.slots[0].parameter=0;assert(decode().textures==1);
    pass.slots[0].clampAxes=1;assert(!decode());
    fx=build(1,true);
    auto filtered=decode();
    assert(filtered && filtered.writes.size()==2 && filtered.writes[1].key==1 && filtered.writes[1].value==3);
    fx[8]=2;assert(!decode());
    fx=build(1);
    pass.slots[0].clampAxes=0;pass.constantCount=1;assert(!decode());

    pass={};
    fx=build(0,false,false,true);
    auto post=decode();
    assert(post && post.nullVertex && post.vertex.empty() && post.pixel[1]==1);
    fx[8]=1;assert(!decode());
    pass.parameters=1;
    for (unsigned i=0;i<4;++i) pass.slots[i].parameter=0;
    fx=build(4,false,true);
    auto shadow=decode();
    assert(shadow && shadow.textures==4 && shadow.writes.size()==4);
    for (unsigned i=0;i<4;++i)
        assert(shadow.writes[i].slot==i && shadow.writes[i].value==0);
    fx[fx.size()-5]='1';assert(!decode());

    // Literal vectors and repeated scalar copies use different opcodes.
    for (unsigned copies:{1u,4u}) {
        std::vector<uint32_t> body(copies==1 ? 49 : 73);
        body[0]=0x46580200; body[1]=0x16fffe; body[2]=0x42415443;
        body[24]=0xafffe; body[25]=0x54494c43; body[26]=4;
        const double values[]={0.25,0.5,-1.0,0};
        std::memcpy(body.data()+27,values,sizeof values);
        body[35]=copies==1 ? 0xcfffe : 0x24fffe;
        body[36]=0x434c5846; body[37]=copies;
        for (unsigned i=0;i<copies;++i) {
            unsigned k=38+i*8;
            body[k]=copies==1 ? 0x10000004 : 0x10000001;
            body[k+1]=body[k+3]=1; body[k+6]=4; body[k+7]=i;
        }
        body.back()=0xffff;
        fo2scene::MaterialPass::Vector row;
        auto read=[&]{ return PackedPrograms::literal(reinterpret_cast<const uint8_t*>(body.data()),body.size()*4,row); };
        assert(read() && row[0]==0.25f && row[2]==(copies==1 ? -1.f : 0.25f));
        body[42]=1;assert(!read());
        body[42]=0;body[28]=0x7ff00000;assert(!read());
        body.pop_back();assert(!read());
    }

    // Box4 has an inline pixel shader with a compiler comment. Only the
    // fingerprinted payload may use this fixed layout.
    std::vector<uint32_t> box(589);
    box[466]=0xffff0101;box[467]=0x003afffe;box[468]=0x42415443;box[556]=0xffff;
    fx.resize(box.size()*4);
    std::memcpy(fx.data(),box.data(),fx.size());
    const auto digest=PackedPrograms::box4Digest;
    assert(!PackedPrograms::box4(fx,"unknown"));
    const auto postProcess=PackedPrograms::box4(fx,digest);
    assert(postProcess && postProcess.nullVertex && postProcess.vertex.empty());
    assert(postProcess.pixel.size()==91 && postProcess.textures==4 && postProcess.writes.size()==24);
    for (unsigned slot=0;slot<4;++slot) {
        const auto* writes=postProcess.writes.data()+6*slot;
        assert(writes->kind==PackedPrograms::Write::Texture && writes->slot==slot && writes->value==slot);
        unsigned states[8]{};
        for (unsigned i=1;i<6;++i) {
            const auto& w=writes[i];
            assert(w.kind==PackedPrograms::Write::Sampler && w.slot==slot && w.key<8);
            states[w.key]=w.value;
        }
        assert(states[1]==3 && states[2]==3 && states[5]==2 && states[6]==1 && states[7]==2);
    }
    fx[556*4]=0;assert(!PackedPrograms::box4(fx,digest));
    fx[556*4]=0xff;fx.pop_back();assert(!PackedPrograms::box4(fx,digest));
}
