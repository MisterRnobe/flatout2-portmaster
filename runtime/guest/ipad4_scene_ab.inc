// Test build only. One producer. Never persist host pointers.
namespace sceneab {
using namespace fo2scene;
using fo2host::pipeline::now;
struct Recorder {
    FILE* file=nullptr;
    unsigned frame=0,depth=0,bytes=0;
    bool failed=false;
    void put(const void* data,size_t n) {
        if (!file || failed || !n) return;
        if (n>(192u<<20)-bytes || std::fwrite(data,1,n,file)!=n) failed=true;
        else bytes+=n;
    }
    void event(unsigned tag,unsigned key,const void* data=nullptr,unsigned n=0) {
        if (!file) return;
        unsigned head[]={tag,key,n};
        put(head,sizeof head); put(data,n);
    }
    void boundary() {
        if (++frame==160) file=std::fopen("observe.bin","wb");
        if (frame==224) {
            if (file && std::fclose(file)) failed=true;
            file=nullptr;
            std::fprintf(stderr,"[OBS TRACE] bytes=%u ok=%d\n",bytes,bytes && !failed);
        }
        event(1,frame);
    }
    void bucket(unsigned slot,const fo2guest::SceneBucket& b) {
        if (!file) return;
        for (size_t i=0;i<b.size();++i) event(6,slot,b[i].data(),16);
    }
};
static thread_local Recorder rec;
struct Call {
    Call(unsigned va,const fo2guest::SceneGroup& group,unsigned material) {
        if (va==0x4c9dc0 && fo2RaceSceneVisible()) rec.boundary();
        ++rec.depth;
        if (!rec.file) return;
        uint32_t args[]={g_eax,g_ecx,g_esi,g_esp,material,group.slotIndex,group.count,
            group.world ? *group.world : 0,g_fpu_cw};
        rec.event(2,va,args,sizeof args);
        if (group.entries) rec.event(5,group.slotIndex,group.entries,group.count*sizeof(*group.entries));
    }
    ~Call() { rec.event(3,sceneSubmitted); --rec.depth; }
};
struct Counts { unsigned tests=0,hits=0,errors=0; };
static thread_local Counts materials,meshes,poses;
static bool check() { return rec.frame>=160 && rec.frame<224; }
static bool delta() {
    // Warm up during the capture and verify every hit. Then alternate ABBA.
    return check() || (rec.frame>=224 && (rec.frame%4==1 || rec.frame%4==2));
}
struct Dependency {
    uint32_t address,size,offset;
};
struct CachedMaterial {
    unsigned id=0,slot=0;
    bool lit=false,valid=false;
    Material value;
    std::vector<Dependency> deps;
    std::vector<unsigned char> data;
    void add(unsigned a,const void* p,size_t n) {
        if (!valid) return;
        if (!p || deps.size()>=128 || n>8192-data.size()) { valid=false; return; }
        deps.push_back({a,unsigned(n),unsigned(data.size())});
        auto b=static_cast<const unsigned char*>(p);
        data.insert(data.end(),b,b+n);
    }
};
static thread_local CachedMaterial* recording=nullptr;
static bool equal(const Material& a,const Material& b) {
    return a.part==b.part && a.detail==b.detail && a.damage==b.damage && a.cubes==b.cubes &&
        a.baseColor==b.baseColor && a.puddle==b.puddle && a.unlit==b.unlit &&
        a.tree==b.tree && a.cutout==b.cutout && a.surface.layered==b.surface.layered &&
        a.surface.environment==b.surface.environment && a.surface.roughness==b.surface.roughness &&
        a.surface.metallic==b.surface.metallic;
}
template<class View,class Build>
void material(unsigned id,unsigned slot,bool lit,Material& out,View view,Build build) {
    rec.event(8,id);
    if (!delta()) { build(); return; }
    static thread_local std::array<CachedMaterial,512> cache;
    auto& e=cache[((id>>2)*2654435761u)>>23];
    ++materials.tests;
    bool same=e.valid && e.id==id && e.slot==slot && e.lit==lit;
    if (same) for (auto d:e.deps) {
        auto p=view(d.address,d.size);
        if (!p || std::memcmp(p,e.data.data()+d.offset,d.size)) { same=false; break; }
    }
    if (same) {
        ++materials.hits;
        if (check()) {
            build();
            if (!equal(out,e.value)) { ++materials.errors; e.valid=false; }
        } else out=e.value;
        return;
    }
    e.deps.clear(); e.data.clear();
    e.id=id; e.slot=slot; e.lit=lit; e.valid=true;
    recording=&e;
    struct Reset { ~Reset(){ recording=nullptr; } } reset;
    build();
    e.value=out;
}
struct Resident {
    uint32_t object=0,h[13]{};
    Mesh mesh{};
    std::weak_ptr<const Resource> v,i;
    uint64_t vr=0,ir=0;
};
static Resident& entry(unsigned a) {
    static thread_local std::array<Resident,1024> table;
    return table[((a>>2)*2654435761u)>>22];
}
template<class View>
bool reuse(View view,const Instance& inst,unsigned id,Packet& packet) {
    ++meshes.tests;
    auto a=inst.object;
    auto& e=entry(a);
    if (!a || e.object!=a) return false;
    auto h=view(a,52);
    if (!h || std::memcmp(e.h,h,52)) return false;
    uint32_t v[3],ib;
    auto vp=view(e.h[9]+28,12),ip=view(e.h[10]+28,4);
    if (!vp || !ip) return false;
    std::memcpy(v,vp,12); std::memcpy(&ib,ip,4);
    if (v[0]!=e.mesh.stride || v[2]!=e.mesh.vb || ib!=e.mesh.ib) return false;
    auto vertex=resources.get(v[2],false),index=resources.get(ib,true);
    if (!vertex || !index || vertex->revision!=e.vr || index->revision!=e.ir ||
        vertex!=e.v.lock() || index!=e.i.lock()) return false;
    Item item{e.mesh,std::move(vertex),std::move(index)};
    item.mesh.world=inst.world; item.mesh.instance=id;
    ++meshes.hits;
    if (check()) {
        auto read=[&](uint32_t addr,void* out,size_t n) {
            auto p=view(addr,n); if (!p) return false;
            std::memcpy(out,p,n); return true;
        };
        if (!fo2guest::GroupMeshes::check(read,inst,id,item)) ++meshes.errors;
        return false; // capture the complete original path too
    }
    packet.items.push_back(std::move(item));
    return true;
}
template<class View>
void remember(View view,unsigned a,const Item& item) {
    auto& m=item.mesh;
    if (!m.vb || !m.ib || !item.vertex || !item.index || item.vertex->dynamic || item.index->dynamic ||
        !m.updatedVertices.empty() || !m.updatedIndices.empty()) return;
    auto p=view(a,52);
    if (!p) return;
    auto& e=entry(a);
    std::memcpy(e.h,p,52);
    e.object=a; e.mesh=m; e.v=item.vertex; e.i=item.index;
    e.vr=item.vertex->revision; e.ir=item.index->revision;
}
static void report() {
    if (rec.frame>=160) {
        std::fprintf(stderr,"[OBS AB] frame=%u mode=%u material=%u/%u mesh=%u/%u pose=%u/%u errors=%u\n",
            rec.frame,check()?2u:unsigned(delta()),materials.hits,materials.tests,meshes.hits,meshes.tests,
            poses.hits,poses.tests,materials.errors+meshes.errors+poses.errors);
    }
    materials={}; meshes={}; poses={};
}
}
namespace sceneab {
static void captureItem(unsigned object,const Item& item) {
    auto& m=item.mesh;
    uint32_t meta[]={m.vertices,m.triangles,m.stride,m.base,m.minimum,m.start,m.vb,m.ib,
        m.instance,m.strip,m.uvOffset,unsigned(item.vertex ? item.vertex->revision : 0),
        unsigned(item.index ? item.index->revision : 0)};
    rec.event(14,object,meta,sizeof meta);
    rec.event(15,object,m.updatedVertices.data(),m.updatedVertices.size());
    rec.event(16,object,m.updatedIndices.data(),m.updatedIndices.size());
}
bool driver(uint32_t object,uint32_t pose,Item& item,const Matrix* bones,unsigned n,size_t& budget) {
    if (rec.file) {
        rec.event(17,pose,bones,n*64);
        captureItem(object,item);
        rec.event(18,object,item.vertices().data()+size_t(item.first())*item.mesh.stride,
                  item.mesh.vertices*item.mesh.stride);
    }
    if (!delta() || !item.vertex || item.vertex->dynamic) return skinDriver(item,bones,n,budget);
    struct Pose {
        uint32_t object=0,pose=0,first=0,count=0,n=0;
        uint64_t revision=0;
        std::weak_ptr<const Resource> source;
        Snapshot stream;
        Matrix world;
        std::vector<Matrix> bones;
    };
    static thread_local std::array<Pose,64> cache;
    auto& e=cache[(((object>>2)*2654435761u)^((pose>>2)*2246822519u))>>26];
    ++poses.tests;
    auto& m=item.mesh;
    const auto first=item.first();
    if (m.stride!=36 || m.uvOffset!=28 || m.vertices>4096) return skinDriver(item,bones,n,budget);
    if (e.stream && e.object==object && e.pose==pose && e.first==first && e.count==m.vertices &&
        e.n==n && e.revision==item.vertex->revision && e.source.lock()==item.vertex &&
        !std::memcmp(e.bones.data(),bones,64*n) && e.stream->bytes.size()<=budget) {
        ++poses.hits;
        if (check()) {
            if (!skinDriver(item,bones,n,budget)) return false;
            if (item.vertices()!=e.stream->bytes || m.world!=e.world) ++poses.errors;
        } else {
            budget-=e.stream->bytes.size();
            item.vertex=e.stream; m.world=e.world; m.base=m.vb=0; m.stride=32; m.uvOffset=24;
            m.updatedVertices.clear(); item.bounded=false;
        }
        return true;
    }
    auto src=item.vertex;
    if (!skinDriver(item,bones,n,budget)) return false;
    e.object=object; e.pose=pose; e.first=first; e.count=m.vertices; e.n=n;
    e.revision=src->revision; e.source=src; e.stream=item.vertex; e.world=m.world;
    e.bones.assign(bones,bones+n);
    return true;
}
}
