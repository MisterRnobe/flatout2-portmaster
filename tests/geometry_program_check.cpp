#include "../runtime/d3d9_metal/program_storage.h"
#include "../runtime/guest/program_input.h"
#include <cassert>
#include <cstring>

int main() {
    using namespace fo2guest::gfx;
    assert(!backendAllocateGeometry(0,0,false) && !backendAllocateGeometry(8,1,true));
    for (unsigned indexBytes:{0u,2u,4u}) {
        auto buffer=backendAllocateGeometry(16,indexBytes,true);
        assert(buffer && buffer->indexBytes==indexBytes && buffer->dynamic);
        uint32_t first=12,last=43;
        assert(buffer->upload(0,&first,4,false));
        assert(!buffer->upload(13,&first,4,true));
        assert(buffer->upload(12,&last,4,true));
        assert(buffer->upload(4,&first,4,false));
        auto retained=buffer->data;
        buffer.reset();
        uint32_t expected[]={0,first,0,last};
        assert(!std::memcmp(retained->bytes.data(),expected,sizeof(expected)));
    }

    D3DVERTEXELEMENT9 elements[]={{0,0,2,0,0,0},{0,12,4,0,10,0},{0xff,0,17,0,0,0}};
    auto declaration=fo2guest::program::readDeclaration(elements);
    auto& layout=static_cast<fo2metal::DeclarationStorage*>(declaration.get())->layout;
    assert(layout.size()==2 && layout.fields[1].offset==12);
    uint32_t count=2;
    D3DVERTEXELEMENT9 output[3]{};
    assert(fo2guest::program::queryProgram(declaration.get(),output,&count)==D3DERR_INVALIDCALL);
    assert(!fo2guest::program::queryProgram(declaration.get(),nullptr,&count) && count==3);
    assert(!fo2guest::program::queryProgram(declaration.get(),output,&count));
    assert(!std::memcmp(elements,output,sizeof(elements)));

    using namespace fo2guest::program;
    try {
        readDeclaration(elements,2);
        assert(false);
    } catch (const std::runtime_error&) {}
    D3DVERTEXELEMENT9 unusual[]={{0,0,D3DDECLTYPE_UDEC3,0,0,0},
        {0,4,D3DDECLTYPE_FLOAT16_2,0,D3DDECLUSAGE_TEXCOORD,2},{0xff,0,17,0,0,0}};
    auto retained=readDeclaration(unusual,3);
    const auto& fields=static_cast<fo2metal::DeclarationStorage*>(retained.get())->layout.fields;
    assert(fields.size()==2 && !fields[0].supported && fields[1].supported && fields[1].index==2);
    unusual[0].Type=0;
    assert(!queryProgram(retained.get(),output,&count) && output[0].Type==D3DDECLTYPE_UDEC3);

    // Embedded end tokens in comments and instruction operands are data.
    const uint32_t tokens[]={0xfffe0200,0x0001fffe,0xffff,0x01000001,0xffff,0xffff};
    uint8_t unaligned[sizeof tokens+1];
    std::memcpy(unaligned+1,tokens,sizeof tokens);
    auto code=shaderBytes(unaligned+1,6);
    assert(code.size()==sizeof tokens && !std::memcmp(code.data(),tokens,sizeof tokens));
    try {
        shaderBytes(unaligned+1,5);
        assert(false);
    } catch (const std::runtime_error&) {}

    const std::vector<uint32_t> vs{0xfffe0101,0xffff},ps{0xffff0101,0xffff};
    auto* material=backendCreateMaterialBindings(4,vs,ps);
    assert(backendVerifyMaterialPrograms(material,vs,ps));
    assert(!backendVerifyMaterialPrograms(material,ps,vs));
    auto pair=backendMaterialPrograms(material);
    auto program=static_cast<fo2metal::ShaderStorage*>(pair.pixel)->shared_from_this();
    backendDestroyMaterialBindings(material);
    uint32_t bytes=0;
    assert(!fo2guest::program::queryProgram(program.get(),nullptr,&bytes) && bytes==ps.size()*4);
    std::vector<uint32_t> words(ps.size());
    assert(!fo2guest::program::queryProgram(program.get(),words.data(),&bytes) && words==ps);
    auto vertex=backendAllocateProgram(fo2guest::program::shaderBytes(vs.data()),true);
    assert(!fo2guest::program::queryProgram(vertex.get(),words.data(),&bytes) && words==vs);
}
