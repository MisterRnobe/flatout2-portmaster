#include "../runtime/content/model.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <string>
#ifdef __APPLE__
#include "../runtime/content/apple_assets.h"
#endif

using namespace fo2content;

// The optional local check reads every model from a real game pack.
// The portable fixture below needs neither Apple headers nor game assets.
static Digest checksum(const void* ptr,size_t n) {
    Digest d{};
    for (size_t i=0;i<n;++i) d[i%32]^=static_cast<const uint8_t*>(ptr)[i];
    return d;
}
static void put(Bytes& bytes,size_t pos,uint32_t value) {
    std::memcpy(bytes.data()+pos,&value,4);
}
static void fixture(const char* path,uint32_t last,uint32_t count) {
    Bytes vertices(96),indices{0,0,1,0,uint8_t(last),0},mesh(140);
    put(mesh,0,2); put(mesh,4,1); put(mesh,8,1);
    put(mesh,108+12,3); put(mesh,108+16,1); put(mesh,108+24,count);
    Bytes file(48),directory;
    std::memcpy(file.data(),"FAC1",4);
    put(file,4,3);
    auto add=[&](uint32_t type,uint32_t stride,uint32_t layout,uint32_t n,const Bytes& payload) {
        Bytes entry(92);
        put(entry,0,type); put(entry,4,stride); put(entry,8,layout); put(entry,12,n);
        auto digest=checksum(payload.data(),payload.size());
        if (type!=Mesh) {
            std::memcpy(entry.data()+16,digest.data(),32);
            std::memcpy(mesh.data()+(type==Vertices ? 12 : 60),entry.data(),48);
        }
        std::memcpy(entry.data()+48,digest.data(),32);
        file.resize((file.size()+15)&~size_t(15));
        put(entry,80,file.size()); put(entry,88,payload.size());
        directory.insert(directory.end(),entry.begin(),entry.end());
        file.insert(file.end(),payload.begin(),payload.end());
    };
    add(Vertices,32,0x112,3,vertices);
    add(Indices,2,0,3,indices);
    add(Mesh,0,0,0,mesh);
    auto digest=checksum(directory.data(),directory.size());
    std::memcpy(file.data()+8,digest.data(),32);
    file.insert(file.end(),directory.begin(),directory.end());
    std::ofstream(path,std::ios::binary).write(reinterpret_cast<const char*>(file.data()),file.size());
}
int main(int argc,char** argv) {
    if (argc<2) return 1;
#ifdef __APPLE__
    if (argc>2) {
        Pack pack(argv[1],sha);
        size_t draws=0;
        for (int i=2;i<argc;++i) {
            Digest key{};
            assert(std::strlen(argv[i])==64);
            for (unsigned j=0;j<32;++j)
                assert(std::sscanf(argv[i]+2*j,"%2hhx",&key[j])==1);
            auto model=readModel(pack,key);
            assert(model);
            draws+=model->surfaces.size();
        }
        std::printf("Loaded %d models and %zu surfaces\n",argc-2,draws);
        return 0;
    }
#endif
    // The test runner supplies a fresh temporary directory.
    const std::string path=std::string(argv[1])+"/fixture.bin";
    fixture(path.c_str(),2,3);
    Pack pack(path.c_str(),checksum);
    auto model=readModel(pack,{});
    assert(model && model->streams.size()==2 && model->surfaces.size()==1);
    assert(model->surfaces.front().indexCount==3 && !model->surfaces.front().strip);
    fixture(path.c_str(),3,3);
    Pack badIndex(path.c_str(),checksum);
    assert(!readModel(badIndex,{}));
    fixture(path.c_str(),2,UINT32_MAX);
    Pack badCount(path.c_str(),checksum);
    assert(!readModel(badCount,{}));
}
