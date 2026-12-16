// Production constructors never resume in a removed parser block.
extern "C" [[noreturn]] void fo2_model_failure(uint32_t address) {
    std::fprintf(stderr,"[FO2 MODEL ERROR] FAC1 required at %08x\n",address);
    throw GuestStop("FAC1 model constructor cannot continue");
}

#if defined(FO2_METAL) && defined(__APPLE__)
namespace {
bool pendingModelIO() {
    const auto manager=read32(0x8da72c);
    return manager && read32(manager+0x58)!=read32(manager+0x5c);
}

std::map<uint32_t,fo2content::ModelTables> nativeModels;
const fo2content::ModelTables& nativeModel(uint32_t stack) {
    const auto it=nativeModels.find(read32(stack+0x4c));
    if (it==nativeModels.end()) fo2_model_failure(0x58d20a);
    return it->second;
}

// Independent of file reads, the original manager can have outstanding
// operations when entering a new section. Keep that synchronization.
void drainModelIO() {
    while (pendingModelIO()) {
        const auto saved=g_eax;
        g_eax=read32(0x8da72c);
        callGuest(0x559d50,{});
        g_eax=saved;
    }
}
}
#endif
#include "model_resources.inc"
#include "model_arrays.inc"

#if defined(FO2_METAL) && defined(__APPLE__)
template<class Tables>
static int writeModelSurfaces(uint32_t stack,uint32_t dest,bool after,const Tables& table) {
    const auto count=uint32_t(table.surfaces.size());
    const auto streams=read32(stack+0x24);
    if (!streams || !count || !memory->readable(streams,20*table.streams.size())) return 0;
    const uint32_t size=count*sizeof(fo2guest::ModelSurface);
    if (after) dest-=size;
    if (!dest || !memory->writable(dest,size)) return 0;
    // The guest read helper drains outstanding asynchronous work first.
    if (!after && pendingModelIO()) return 0;
    std::vector<fo2guest::ModelStream> live(table.streams.size());
    std::memcpy(live.data(),ptr(streams,live.size()*20),live.size()*20);
    for (size_t j=0;j<live.size();++j) {
        const auto& spec=table.streams[j];
        if (live[j].count!=spec.count || live[j].stride!=spec.stride ||
            live[j].layout!=spec.layout) return 0;
    }
    std::vector<fo2guest::ModelSurface> rows;
    rows.reserve(count);
    for (const auto& s:table.surfaces) {
        const auto mat=read32(stack+0x250+4*s.material);
        if (!mat || !memory->readable(mat,0x94)) return 0;
        auto row=fo2guest::makeSurface(s,live[s.vertexStream],live[s.indexStream],
                                       mat,read32(mat+0x14),read32(mat+0x90));
        if (!row) return 0;
        rows.push_back(*row);
    }
    if (after) {
        if (std::memcmp(ptr(dest,size),rows.data(),size))
            throw GuestStop("FAC1 surface object mismatch");
    } else {
        std::memcpy(ptr(dest,size),rows.data(),size);
        write32(stack+0x18,count);
        write32(stack+0x1c,0);
        write32(stack+0x20,rows.back().topology);
        write32(stack+0x54,rows.back().indices);
    }
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL SURFACES] mode=%s count=%u\n",after ? "compare" : "direct",count);
    return !after;
}
#endif

#if defined(FO2_METAL) && defined(__APPLE__)
template<class Row>
static void verifyModelNode(uint32_t root,unsigned kind,uint32_t dest,const Row& row,
                            const void* name,size_t length,const void* matrix) {
    if (!kind) {
        const auto links=read32(dest+0x30);
        if (std::memcmp(ptr(dest+8,40),row.bounds.data(),40) ||
            read32(dest+0x34)-links!=4*row.refs.size())
            throw GuestStop("FAC1 group bounds or size mismatch");
        for (size_t j=0;j<row.refs.size();++j)
            if (read32(links+4*j)!=read32(root+0x10)+52*row.refs[j])
                throw GuestStop("FAC1 surface link mismatch");
    } else {
        const auto str=dest+0xcc;
        const auto text=read32(str+24)<16 ? str+4 : read32(str+4);
        if (read32(str+20)!=length || std::memcmp(ptr(text,length+1),name,length+1) ||
            std::memcmp(ptr(dest+0x40,64),matrix,64) || std::memcmp(ptr(dest+0x80,64),matrix,64))
            throw GuestStop("FAC1 node name or transform mismatch");
        if (kind==1) {
            if (read32(dest+0x108)!=row.refs.size()) throw GuestStop("FAC1 mesh size mismatch");
            float step;
            std::memcpy(&step,ptr(0x67dbe8,4),4);
            for (uint32_t j=0;j<row.refs.size();++j) {
                const auto group=read32(root+0x14)+60*row.refs[j];
                const float distance=float(double(j)*step);
                if (read32(dest+0xf0+8*j)!=group ||
                    std::memcmp(ptr(dest+0xf4+8*j,4),&distance,4))
                    throw GuestStop("FAC1 mesh link or distance mismatch");
                if (!j && std::memcmp(ptr(dest+0x14,40),ptr(group+8,40),40))
                    throw GuestStop("FAC1 mesh bounds mismatch");
            }
        }
    }
}
#endif

#ifndef FO2_DIRECT_MODELS
#include "model_reference.inc"
#endif
#include "model_nodes.inc"
#if defined(FO2_METAL) && defined(__APPLE__)
namespace {
// The session owns a stable table entry across guest callbacks. Only
// the temporary string storage is visible to the guest.
struct ModelPathSession {
    const uint32_t stack;
    uint32_t scratch=0;

    void open(uint32_t path) {
        const auto name=guestString(path);
        auto& pack=fo2content::assets();
        const auto link=fo2content::findModelPath(pack,name);
        auto tables=link ? fo2content::readModelTables(pack,*link) : std::nullopt;
        if (!tables) {
            std::fprintf(stderr,"[FO2 MODEL ERROR] missing or invalid FMD1 tables for %s, rebuild FAC1\n",name.c_str());
            fo2_model_failure(0x58d20a);
        }
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL FILE] raw=%u streams=%zu materials=%zu nodes=%zu,%zu,%zu storage=fac1 path=%s\n",
                         link->raw,tables->streams.size(),tables->materials.size(),tables->objects[0].size(),
                         tables->objects[1].size(),tables->objects[2].size(),name.c_str());
        scratch=allocate(0x4000);
        nativeModels.emplace(scratch,std::move(*tables));
        write32(stack+0x4c,scratch);
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL TABLES] format=FMD1 id=%08x\n",scratch);
    }

    void resume() {
        nativeModel(stack);
        scratch=read32(stack+0x4c);
    }

    void close() {
        if (!scratch) return;
        nativeModels.erase(scratch);
        write32(stack+0x4c,0);
        heaps->free(GuestHeaps::process,scratch);
        scratch=0;
    }
    ~ModelPathSession() { close(); }
};
}
#endif
#include "model_constructor.inc"
