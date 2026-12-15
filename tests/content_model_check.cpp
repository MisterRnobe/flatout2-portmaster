#include "../runtime/scene/model_bindings.h"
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
static void bindings(Pack& pack,const Model& model) {
    using namespace fo2scene;
    using Hit=ModelBindings::Hit;
    ModelBindings cache(pack);
    auto v=std::make_shared<Resource>(),i=std::make_shared<Resource>();
    v->bytes=model.streams[0].bytes;
    i->index=true;
    i->bytes=model.streams[1].bytes;
    fo2scene::Mesh mesh{3,1,32,0,0,0,1,2,0,identity};
    Item original{mesh,v,i};
    original.motionKey=123;
    Packet packet;
    packet.material.surface.layered=true;
    packet.material.baseColor=81;
    packet.items.push_back(original);
    packet.material.part=VehiclePart::ScaleSpring;
    assert(!cache.bind(packet,true).pairs && packet.items[0].index==i);
    packet.material.part=VehiclePart::None;
    const auto stats=cache.bind(packet,true);
    assert(stats.pairs==1 && stats.layered==1 && stats.indicesOnly==0);
    assert(packet.material.baseColor==81 && packet.items[0].motionKey==123);
    auto first=original;
    assert(cache.bind(first)==Hit::Both && first.valid());
    assert(first.vertex!=v && first.index!=i && first.motionKey==123);
    assert(first.vertices()==v->bytes && first.indices()==i->bytes);
    auto copy=original;
    copy.index=std::make_shared<Resource>(*i);
    assert(cache.bind(copy)==Hit::Both && copy.vertex==first.vertex && copy.index==first.index);

    // Rewritten vertices must take effect even if all handles are unchanged.
    v->bytes[0]=42;
    ++v->revision;
    packet.items[0]=original;
    assert(cache.bind(packet,true).indicesOnly==1 && packet.items[0].vertex==v);
    auto damaged=original;
    assert(cache.bind(damaged)==Hit::Indices && damaged.vertex==v);
    assert(damaged.vertices()[0]==42 && first.vertices()[0]==0);
    auto pending=original;
    pending.mesh.vb=0;
    pending.mesh.updatedVertices=v->bytes;
    pending.vertex.reset();
    assert(cache.bind(pending)==Hit::Indices && !pending.vertex && pending.vertices()[0]==42);
    v->bytes[0]=0;
    ++v->revision;
    auto repaired=original;
    assert(cache.bind(repaired)==Hit::Both && repaired.vertex==first.vertex);
    auto streamed=original;
    v->dynamic=true;
    assert(cache.bind(streamed)==Hit::Indices && streamed.vertex==v);
    v->dynamic=false;
    auto wrong=original;
    wrong.mesh.strip=true;
    assert(cache.bind(wrong)==Hit::None);
    wrong=original;
    wrong.mesh.stride=36;
    assert(cache.bind(wrong)==Hit::None);
    i->bytes[0]=1;
    ++i->revision;
    assert(cache.bind(original)==Hit::None && original.index==i && first.indices()[0]==0);
    i->bytes[0]=0;
    ++i->revision;
    assert(cache.bind(original)==Hit::Both);
    cache.prune();
}
int main(int argc,char** argv) {
    if (argc<2) return 1;
#ifdef __APPLE__
    if (argc>2) {
        Pack pack(argv[1],sha);
        size_t draws=0;
        fo2scene::ModelBindings cache(pack);
        for (int i=2;i<argc;++i) {
            Digest key{};
            assert(std::strlen(argv[i])==64);
            for (unsigned j=0;j<32;++j)
                assert(std::sscanf(argv[i]+2*j,"%2hhx",&key[j])==1);
            auto model=readModel(pack,key);
            assert(model);
            std::vector<fo2scene::Snapshot> sources;
            for (auto& stream:model->streams) {
                auto source=std::make_shared<fo2scene::Resource>();
                source->bytes=std::move(stream.bytes);
                source->index=stream.type==Indices;
                sources.push_back(source);
            }
            for (auto& surface:model->surfaces) {
                const auto stride=model->streams[surface.vertexStream].stride;
                const auto tris=surface.strip ? surface.indexCount-2 : surface.indexCount/3;
                fo2scene::Mesh mesh{surface.vertexCount,tris,stride,0,surface.firstVertex,
                                    surface.firstIndex,1,2,0,fo2scene::identity};
                mesh.strip=surface.strip;
                fo2scene::Item item{mesh,sources[surface.vertexStream],sources[surface.indexStream]};
                assert(item.valid() && cache.bind(item)==fo2scene::ModelBindings::Hit::Both);
                assert(item.valid());
            }
            draws+=model->surfaces.size();
            cache.prune();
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
    bindings(pack,*model);
    fixture(path.c_str(),3,3);
    Pack badIndex(path.c_str(),checksum);
    assert(!readModel(badIndex,{}));
    fixture(path.c_str(),2,UINT32_MAX);
    Pack badCount(path.c_str(),checksum);
    assert(!readModel(badCount,{}));
}
