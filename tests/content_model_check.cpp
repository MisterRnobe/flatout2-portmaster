#include "../runtime/guest/model_surfaces.h"
#include "../runtime/content/model_tables.h"
#include "../runtime/content/model_file.h"
#include "../runtime/scene/model_upload.h"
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
static unsigned hashCalls=0;
static Digest checksum(const void* ptr,size_t n) {
    ++hashCalls;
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
    Resources registry;
    auto upload=[&](uint32_t handle,bool index,const Bytes& data,bool dynamic=false) {
        return uploadModel(registry,&pack,true,handle,index,data.size(),0,data.data(),data.size(),true,dynamic);
    };
    auto vertex=upload(1,false,v->bytes);
    auto index=upload(2,true,i->bytes);
    assert(vertex && index && vertex->contentID && index->contentID);
    auto queued=packet;
    queued.items[0].vertex=vertex;
    queued.items[0].index=index;
    ModelBindings cold(pack);
    // A cold draw must neither fingerprint nor read and hash a payload.
    const auto before=hashCalls;
    auto early=cold.bind(queued,true);
    assert(hashCalls==before);
    assert(early.earlyIndices==1 && early.earlyVertices==1 && early.pairs==1);
    assert(queued.items[0].vertex==vertex && queued.items[0].index==index);
    const uint8_t change=42;
    assert(!uploadModel(registry,&pack,false,1,false,v->bytes.size(),0,&change,1,false,false));
    auto changed=registry.get(1,false);
    assert(changed && !changed->contentID && changed->bytes[0]==42 && vertex->bytes[0]==0);
    Item updated{mesh,changed,index};
    assert(cache.bind(updated)==Hit::Indices && updated.vertex==changed);
    assert(!upload(1,false,changed->bytes) && !registry.get(1,false)->contentID);
    assert(!upload(1,false,v->bytes,true) && !registry.get(1,false)->contentID);
    assert(!upload(1,true,v->bytes));
    registry.retire(2);
    assert(!registry.get(2,true) && queued.items[0].valid() && queued.items[0].index==index);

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
static void surfaceObjects() {
    using namespace fo2guest;
    ModelStream v{1,100000,32,0x112,10},i{2,100000,2,0,20};
    Surface s{0,0,3,7,1,6,9,false};
    auto row=makeSurface(s,v,i,100,1,0x10);
    const uint32_t expected[]={100,0,0x80000c10,0x112,32,4,0x30007,9,0x60003,10,20,0,0};
    assert(row && !std::memcmp(&*row,expected,sizeof expected));
    s.strip=true;
    row=makeSurface(s,v,i,100,0,4);
    assert(row && row->triangles==7 && row->topology==5 && row->flags==0xc04);
    assert(!makeSurface(s,v,i,0,0,0) && !makeSurface(s,i,v,100,0,0));
    s.firstIndex=65536;
    assert(!makeSurface(s,v,i,100,0,0));
    s.firstIndex=65535;
    assert(makeSurface(s,v,i,100,0,0));
    i.count=65536;
    assert(!makeSurface(s,v,i,100,0,0));
}

// Compare build-time FMD1 rows against the independent byte-layout reader.
static void checkTables(Pack& pack,const ModelLink& link,const PreparedModel& original) {
    auto tables=readModelTables(pack,link);
    if (original.objects[0].empty() || original.materialRows.empty()) {
        assert(!tables);
        return;
    }
    assert(tables && tables->streams.size()==original.streams.size());
    assert(tables->sectionSize(0)==original.surfaces.size());
    for (size_t i=0;i<original.streams.size();++i) {
        const auto& a=original.streams[i];
        const auto& b=tables->streams[i];
        assert(a.type==b.type && a.count==b.count && a.stride==b.stride &&
               a.layout==b.layout && a.bytes==b.bytes);
    }
    for (size_t i=0;i<original.surfaces.size();++i) {
        const auto& a=original.surfaces[i];
        const auto& b=tables->surfaces[i];
        assert(a.material==b.material && a.vertexStream==b.vertexStream &&
               a.firstVertex==b.firstVertex && a.vertexCount==b.vertexCount &&
               a.indexStream==b.indexStream && a.firstIndex==b.firstIndex &&
               a.indexCount==b.indexCount && a.strip==b.strip);
    }
    assert(tables->materials.size()==original.materials);
    for (size_t i=0;i<tables->materials.size();++i) {
        const auto& src=original.materialRows[i];
        const auto& dst=tables->materials[i];
        assert(dst.parameters==src.parameters);
        for (unsigned j=0;j<4;++j)
            assert(dst.names[j]==reinterpret_cast<const char*>(original.prefix.data()+src.offsets[j]));
    }
    for (unsigned k=0;k<3;++k) {
        assert(tables->sectionSize(k+1)==original.objects[k].size());
        for (size_t i=0;i<original.objects[k].size();++i) {
            const auto& src=original.objects[k][i];
            const auto& dst=tables->objects[k][i];
            assert(src.refs==dst.refs && src.bounds==dst.bounds);
            if (k) {
                assert(dst.name==reinterpret_cast<const char*>(original.tail.data()+src.name));
                assert(!std::memcmp(dst.transform.data(),original.tail.data()+src.data+(k==1 ? 8 : 4),64));
            }
        }
    }
}

int main(int argc,char** argv) {
    surfaceObjects();
    if (argc<2) return 1;
#ifdef __APPLE__
    if (argc>3 && std::string(argv[2])=="--tables") {
        Pack pack(argv[1],sha);
        for (int i=3;i<argc;++i) {
            auto model=openModelPath<AppleSHA256>(pack,argv[i]);
            assert(model && !model->objects[0].empty() && !model->materialRows.empty());
            checkTables(pack,*findModelPath(pack,argv[i]),*model);
        }
        std::printf("Checked %d native models\n",argc-3);
        return 0;
    }
    if (argc==4 && std::string(argv[2])=="--path") {
        Pack pack(argv[1],sha);
        auto model=openModelPath<AppleSHA256>(pack,"A\\B");
        assert(model && model->prefix.size()>=17);
        assert(!std::memcmp(model->prefix.data()+12,argv[3],5));
        assert(openModelPath<AppleSHA256>(pack,"a/b"));
        assert(!openModelPath<AppleSHA256>(pack,"other/b"));
        assert(!openModelPath<AppleSHA256>(pack,"b"));
        return 0;
    }
    if (argc==5 && (std::string(argv[2])=="--file" || std::string(argv[2])=="--reject" || std::string(argv[2])=="--no-materials" || std::string(argv[2])=="--bad-tables")) {
        Pack pack(argv[1],sha);
        auto read=[](const char* path) {
            std::ifstream file(path,std::ios::binary);
            return Bytes(std::istreambuf_iterator<char>(file),{});
        };
        auto packed=read(argv[3]),original=read(argv[4]);
        assert(!packed.empty() && !original.empty());
        if (std::string(argv[2])=="--reject") {
            assert(!openModel<AppleSHA256>(pack,original.size(),packed));
            return 0;
        }
        auto opened=openModel<AppleSHA256>(pack,original.size(),packed);
        assert(opened);
        auto table=std::move(*opened);
        assert(table.size()==original.size());
        ModelLink link{uint32_t(original.size()),uint32_t(packed.size()),sha(packed.data(),packed.size())};
        if (std::string(argv[2])=="--bad-tables") {
            assert(!readModelTables(pack,link));
            return 0;
        }
        checkTables(pack,link,table);
        auto checkWord=[&](size_t pos) {
            uint32_t expected;
            assert(pos+4<=original.size());
            std::memcpy(&expected,original.data()+pos,4);
            assert(table.scalar(pos)==expected);
            assert(!table.scalar(pos+1));
        };
        if (!table.materialRows.empty()) {
            checkWord(0);
            checkWord(4);
        }
        checkWord(table.prefix.size());
        checkWord(table.offset-4);
        assert(!table.scalar(table.offset) && !table.scalar(SIZE_MAX));
        Bytes window(0x4000);
        for (size_t cursor=0;cursor<original.size();) {
            const auto n=table.windowSize(cursor);
            assert(n && n<=window.size() && table.read(cursor,window.data(),n));
            assert(!std::memcmp(window.data(),original.data()+cursor,n));
            cursor+=n;
        }
        assert(table.windowSize(original.size())==0);
        assert(table.read(original.size(),nullptr,0));
        assert(!table.read(original.size()-1,window.data(),2));
        assert(!table.read(SIZE_MAX,window.data(),1));
        assert(!table.read(0,window.data(),SIZE_MAX));
        auto boundary=[&](size_t pos) {
            const auto start=pos ? pos-1 : 0;
            const auto n=std::min<size_t>(53,original.size()-start);
            assert(table.read(start,window.data(),n));
            assert(!std::memcmp(window.data(),original.data()+start,n));
        };
        boundary(table.prefix.size());
        boundary(table.offset);
        boundary(table.tailOffset);
        if (std::string(argv[2])=="--no-materials") {
            assert(table.materialRows.empty() && !table.streams.empty());
            return 0;
        }
        assert(table.materialRows.size()==table.materials);
        uint32_t materialPos=8;
        for (const auto& row:table.materialRows) {
            assert(row.begin==materialPos);
            materialPos+=4;
            for (unsigned slot=0;slot<4;++slot) {
                assert(row.offsets[slot]==materialPos);
                assert(row.lengths[slot]==std::strlen(reinterpret_cast<const char*>(original.data()+materialPos)));
                materialPos+=row.lengths[slot]+1;
                if (!slot) materialPos+=116;
            }
            assert(materialPos==row.end);
        }
        assert(table.materials && !table.streams.empty() && !table.surfaces.empty());
        assert(table.offset+48*table.surfaces.size()<=original.size());
        size_t next=0;
        for (const auto& spec:table.streams) {
            assert(spec.offset>=spec.headerSize());
            boundary(spec.offset-spec.headerSize());
            boundary(spec.offset);
            assert(!std::memcmp(original.data()+spec.offset,spec.bytes.data(),spec.size()));
            const size_t start=spec.offset-spec.headerSize();
            assert(!next || start==next);
            next=spec.offset+spec.size();
            assert(next<=original.size());
            uint32_t header[5]{};
            std::memcpy(header,original.data()+start,spec.headerSize());
            assert(!header[1] && header[2]==spec.count);
            if (spec.type==Vertices) {
                assert(header[0]==1 && header[3]==spec.stride && header[4]==spec.layout);
            } else {
                assert(spec.type==Indices && header[0]==2 && spec.stride==2 && !spec.layout);
            }
        }
        assert(next+4==table.offset);
        size_t pos=table.offset;
        for (const auto& surface:table.surfaces) {
            assert(surface.material<table.materials);
            const auto& v=table.streams.at(surface.vertexStream);
            const auto& i=table.streams.at(surface.indexStream);
            auto row=fo2guest::makeSurface(surface,{1,v.count,v.stride,v.layout,10},
                {2,i.count,i.stride,i.layout,20},surface.material+1,0,0);
            uint32_t fields[12];
            std::memcpy(fields,original.data()+pos,sizeof fields);
            pos+=sizeof fields;
            assert(row && row->material==fields[1]+1 && row->vertices==fields[2]);
            assert(row->layout==fields[3] && row->triangles==fields[4]);
            assert(row->topology==fields[5] && row->indices==fields[6]);
            assert(row->firstVertex*row->stride==fields[9] && row->firstIndex*2u==fields[11]);
        }
        assert(pos==table.tailOffset);
        if (pos+8<=original.size() && !std::memcmp(original.data()+pos+4,"BMOD",4)) {
            for (unsigned kind=0;kind<3;++kind) {
                checkWord(pos);
                const auto& rows=table.objects[kind];
                uint32_t count;
                assert(pos+4<=original.size());
                std::memcpy(&count,original.data()+pos,4);
                pos+=4;
                assert(rows.size()==count);
                for (const auto& row:rows) {
                    assert(pos==table.tailOffset+row.begin && row.name+row.length<row.end);
                    assert(original[table.tailOffset+row.name+row.length]==0);
                    if (!kind) {
                        float b[6];
                        std::memcpy(b,original.data()+table.tailOffset+row.data,sizeof b);
                        double r2=0;
                        for (unsigned k=0;k<3;++k) {
                            assert(row.bounds[k]==b[k]-b[k+3]);
                            assert(row.bounds[k+3]==b[k]+b[k+3]);
                            assert(row.bounds[k+6]==b[k]);
                            r2+=double(b[k+3])*b[k+3];
                        }
                        assert(row.bounds[9]==float(std::sqrt(r2)));
                    } else assert(row.data+(kind==1 ? 72 : 68)<=row.end);
                    if (kind!=2) {
                        uint32_t refs;
                        std::memcpy(&refs,original.data()+table.tailOffset+row.links-4,4);
                        assert(refs==row.refs.size());
                        if (kind==1) checkWord(table.tailOffset+row.links-4);
                    }
                    assert(row.links+4*row.refs.size()==row.end);
                    for (auto id:row.refs) assert(id<(kind ? table.objects[0].size() : table.surfaces.size()));
                    pos=table.tailOffset+row.end;
                }
            }
            assert(pos==original.size());
        } else assert(table.objects[0].empty());
        assert(!openModel<AppleSHA256>(pack,original.size()-1,packed));
        packed.back()^=1;
        assert(!openModel<AppleSHA256>(pack,original.size(),packed));
        return 0;
    }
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
