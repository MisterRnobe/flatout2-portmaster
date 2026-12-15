// The Zoom BFS reader refills a 16 KiB window for both read and seek.
// Streams are owned by the open guest object, including across threads.
#if defined(FO2_METAL) && defined(__APPLE__)
namespace {
struct PreparedModelFile {
    fo2content::PreparedModel model;
    size_t windowBytes=0,scalarWords=0,nativeWords=0;
    std::optional<uint32_t> cursor; // present only for a native path lookup
};
std::map<uint32_t,PreparedModelFile> preparedFiles;

bool strictModels() {
    static const bool enabled=std::getenv("FO2_STRICT_MODELS")!=nullptr;
    return enabled;
}

void modelFallback(uint32_t file,const char* section,uint32_t position) {
    if (!strictModels() && !std::getenv("FO2_CONTENT_TRACE")) return;
    std::fprintf(stderr,"[FO2 MODEL FALLBACK] file=%08x section=%s position=%u strict=%d\n",
                 file,section,position,int(strictModels()));
    if (strictModels()) throw GuestStop("FAC1 strict model fallback");
}

bool pendingModelIO() {
    const auto manager=read32(0x8da72c);
    return manager && read32(manager+0x58)!=read32(manager+0x5c);
}
uint32_t modelPosition(uint32_t file) {
    auto it=preparedFiles.find(file);
    if (it!=preparedFiles.end() && it->second.cursor) return *it->second.cursor;
    return read32(file+0x4008);
}
void advanceModelFile(uint32_t file,uint32_t end) {
    auto& cursor=preparedFiles.at(file).cursor;
    if (cursor) {
        cursor=end;
        return;
    }
    write32(file+0x4008,end);
    write32(file+0x402c,0);
    write32(file+0x4030,0);
}
}
#endif
// A missing FAC1 entry never reaches the prepared refill path. Check
// inside the model constructor so unrelated BFS files are never required
// to have a model record. A loose file need not have the BFS layout.
extern "C" void fo2_model_version(uint32_t stack) {
#if defined(FO2_METAL) && defined(__APPLE__)
    if (!strictModels() && !std::getenv("FO2_CONTENT_TRACE")) return;
    std::lock_guard<MachineMutex> guard(machine);
    const auto file=read32(stack+0x4c);
    const auto it=preparedFiles.find(file);
    if (it==preparedFiles.end()) {
        modelFallback(file,"unprepared",0);
        return;
    }
    const auto& state=it->second;
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL VERSION] file=%08x version=%08x direct=%d\n",
                     file,read32(stack+0xc4),int(state.scalarWords==1 && !state.windowBytes));
    if (strictModels() && (state.scalarWords!=1 || state.windowBytes ||
                           read32(stack+0xc4)!=0x20000 || modelPosition(file)!=4))
        modelFallback(file,"version",0);
#endif
}

// Production constructors never resume in a removed parser block.
extern "C" [[noreturn]] void fo2_model_failure(uint32_t address) {
    std::fprintf(stderr,"[FO2 MODEL ERROR] FAC1 required at %08x\n",address);
    throw GuestStop("FAC1 model constructor cannot continue");
}

static int modelFileIO(uint32_t file,int closing,uint32_t dest,int slot=-1) {
#if defined(FO2_METAL) && defined(__APPLE__)
    std::lock_guard<MachineMutex> guard(machine);
    if (closing) {
        auto it=preparedFiles.find(file);
        if (it!=preparedFiles.end() && std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL READ] raw=%zu window=%zu words=%zu native=%zu\n",
                         it->second.model.size(),it->second.windowBytes,it->second.scalarWords,it->second.nativeWords);
        preparedFiles.erase(file);
        return 0;
    }
    auto it=preparedFiles.find(file);
    const bool native=it!=preparedFiles.end() && it->second.cursor.has_value();
    if (native!=(slot>=0)) return 0;
    const auto position=modelPosition(file);
    if (!native && !position) {
        if (it!=preparedFiles.end()) preparedFiles.erase(it);
        // The archive stores both sizes for raw entries too. Use the same
        // fingerprint lookup for both modes before touching the BFS cursor.
        const auto raw=read32(file+0x4010),packed=read32(file+0x4074);
        auto& pack=fo2content::assets();
        if (!pack.hasModelFile(raw,packed)) return 0;
        const auto archive=read32(file+0x4024);
        if (!archive || !memory->readable(archive,4)) return 0;
        auto fd=fileHandles.find(read32(archive));
        if (fd==fileHandles.end()) return 0;
        const auto offset=read32(file+0x4078);
        fo2content::Bytes input(packed);
        if (::pread(fd->second,input.data(),packed,offset)!=ssize_t(packed)) return 0;
        auto model=fo2content::openModel<fo2content::AppleSHA256>(pack,raw,input);
        if (!model) return 0;
        it=preparedFiles.emplace(file,PreparedModelFile{std::move(*model)}).first;
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL FILE] offset=%u packed=%u raw=%u streams=%zu materials=%u nodes=%zu,%zu,%zu storage=%s\n",
                         offset,packed,raw,it->second.model.streams.size(),it->second.model.materials,
                         it->second.model.objects[0].size(),it->second.model.objects[1].size(),
                         it->second.model.objects[2].size(),
                         (read32(file+0x4070)&1) ? "zlib" : "raw");
    }
    if (it==preparedFiles.end()) return 0;
    const auto& data=it->second.model;
    if (dest) {
        if (slot>=0) {
            if (it->second.windowBytes || it->second.nativeWords!=size_t(slot) ||
                it->second.scalarWords!=size_t(slot)) return 0;
            size_t expected=0;
            if (slot==1) expected=4;
            if (slot==2) expected=data.prefix.size();
            if (slot==3) expected=data.offset-4;
            if (slot>=4) {
                expected=data.tailOffset;
                for (int i=0;i<slot-4;++i) {
                    const auto& rows=data.objects[i];
                    expected=rows.empty() ? expected+4 : data.tailOffset+rows.back().end;
                }
            }
            if (position!=expected) return 0;
        }
        const auto value=data.scalar(position);
        if (!value || pendingModelIO() || !memory->writable(dest,4)) return 0;
        write32(dest,*value);
        advanceModelFile(file,position+4);
        ++it->second.scalarWords;
        if (slot>=0) ++it->second.nativeWords;
        return 1;
    }
    const auto count=data.windowSize(position);
    if (!count) return 0;
    // Every direct block invalidates the window. Any compatibility read
    // must pass this point before the old parser can consume its bytes.
    const char* section=position<8 ? "header" :
                        position<data.prefix.size() ? "materials" :
                        position<data.offset-4 ? "streams" :
                        position<data.tailOffset ? "surfaces" : "objects";
    modelFallback(file,section,position);
    if (!data.read(position,ptr(file+4,count),count))
        throw GuestStop("FAC1 model read outside verified range");
    it->second.windowBytes+=count;
    write32(file+0x402c,count);
    write32(file+0x4030,0);
    return 1;
#else
    return 0;
#endif
}

extern "C" int fo2_model_window(uint32_t file,int closing) {
    return modelFileIO(file,closing,0);
}
extern "C" int fo2_model_scalar(uint32_t file,uint32_t dest) {
    static const bool compare=std::getenv("FO2_COMPARE_MODEL_SCALARS")!=nullptr;
    return dest && !compare && modelFileIO(file,0,dest);
}

// Feed four length-delimited strings to Zoom's own string assignment routine.
// The invalidated BFS window is scratch space until the next file read.
extern "C" uint32_t fo2_model_material(uint32_t stack,uint32_t* lengths) {
#if defined(FO2_METAL) && defined(__APPLE__)
    static const bool compare=std::getenv("FO2_COMPARE_MODEL_MATERIALS")!=nullptr;
    if (lengths && compare) return 0;
    if (!lengths && !compare && !fo2content::verify() && !std::getenv("FO2_CONTENT_TRACE")) return 0;
    std::lock_guard<MachineMutex> guard(machine);
    const auto file=read32(stack+0x4c);
    auto it=preparedFiles.find(file);
    if (it==preparedFiles.end()) return 0;
    const auto& model=it->second.model;
    const auto& rows=model.materialRows;
    const auto index=read32(stack+0x14);
    if (index>=rows.size() || read32(stack+0xa0)!=rows.size() || read32(stack+0xc4)!=0x20000) return 0;
    const auto& row=rows[index];
    const auto position=modelPosition(file);
    if (lengths) {
        if (position!=row.begin || pendingModelIO() || row.end-row.begin>0x4000) return 0;
        uint32_t cursor=file+4;
        for (unsigned i=0;i<4;++i) {
            lengths[i]=row.lengths[i];
            std::memcpy(ptr(cursor,lengths[i]+1),model.prefix.data()+row.offsets[i],lengths[i]+1);
            cursor+=lengths[i]+1;
        }
        std::memcpy(ptr(stack+0x1a0,24),row.parameters.data(),24);
        std::memcpy(ptr(stack+0x1c0,68),row.parameters.data()+24,68);
        advanceModelFile(file,row.end);
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL MATERIAL] mode=direct slot=%u\n",index);
        return file+4;
    }
    // Compare the actual values passed to the material factory. The game
    // owns heap-backed strings and switches to inline storage below 16 bytes.
    if (position!=row.end || std::memcmp(ptr(stack+0x1a0,24),row.parameters.data(),24) ||
        std::memcmp(ptr(stack+0x1c0,68),row.parameters.data()+24,68))
        throw GuestStop("FAC1 material parameter mismatch");
    for (unsigned i=0;i<4;++i) {
        const auto str=stack+0x130+28*i;
        const auto data=read32(str+24)<16 ? str+4 : read32(str+4);
        const auto size=row.lengths[i];
        if (read32(str+20)!=size || std::memcmp(ptr(data,size+1),model.prefix.data()+row.offsets[i],size+1))
            throw GuestStop("FAC1 material string mismatch");
    }
    if (compare && std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL MATERIAL] mode=compare slot=%u\n",index);
#endif
    return 0;
}

// Use the original allocation, lock and unlock calls. Phase 0 supplies
// constructor inputs, 1 fills a locked buffer and 2 checks an original read.
#if defined(FO2_METAL) && defined(__APPLE__)
static int modelStreamIO(uint32_t stack,uint32_t row,uint32_t kind,
                         uint32_t dest,uint32_t length,int phase,
                         fo2guest::ModelStream* output) {
    static const bool compare=std::getenv("FO2_COMPARE_MODEL_STREAMS")!=nullptr;
    if (compare!=(phase==2)) return 0;
    std::lock_guard<MachineMutex> guard(machine);
    const auto file=read32(stack+0x4c);
    auto it=preparedFiles.find(file);
    if (it==preparedFiles.end() || (!compare && pendingModelIO())) return 0;
    const auto& model=it->second.model;
    const auto base=read32(stack+0x24);
    constexpr uint32_t step=sizeof(fo2guest::ModelStream);
    if (!base || row<base || (row-base)%step || read32(stack+0xc4)!=0x20000) return 0;
    const auto index=(row-base)/step;
    const auto& specs=model.streams;
    if (index>=specs.size() || read32(stack+0x1c)!=specs.size()-index) return 0;
    const auto& spec=specs[index];
    const uint32_t type=spec.type==fo2content::Vertices ? 1 : 2;
    const auto position=modelPosition(file);
    if (!phase) {
        if (position!=spec.offset-spec.headerSize()) return 0;
        if (output) {
            *output={type,spec.count,spec.stride,spec.layout,0};
        } else {
            write32(stack+0x10,type);
            write32(stack+0xd0,0);
            write32(stack+0xd4,spec.count);
            if (type==1) {
                write32(stack+0xd8,spec.stride);
                write32(stack+0xdc,spec.layout);
            }
        }
        advanceModelFile(file,spec.offset);
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL HEADER] kind=%u bytes=%u\n",type,spec.size());
        return type;
    }
    const auto end=spec.offset+spec.size();
    if (type!=kind || length!=spec.size() || position!=(compare ? end : spec.offset) ||
        !dest || !memory->writable(dest,length)) return 0;
    const auto* src=spec.bytes.data();
    if (compare) {
        if (std::memcmp(ptr(dest,length),src,length))
            throw GuestStop("FAC1 stream payload mismatch");
    } else {
        std::memcpy(ptr(dest,length),src,length);
        advanceModelFile(file,end);
    }
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL STREAM] mode=%s kind=%u bytes=%u\n",
                     compare ? "compare" : "direct",type,length);
    return !compare;
}
#endif

extern "C" int fo2_model_stream(uint32_t stack,uint32_t row,uint32_t kind,
                                uint32_t dest,uint32_t length,int phase) {
#if defined(FO2_METAL) && defined(__APPLE__)
    return modelStreamIO(stack,row,kind,dest,length,phase,nullptr);
#else
    return 0;
#endif
}

#include "model_resources.inc"
#include "model_arrays.inc"

extern "C" void fo2_model_word(uint32_t stack,unsigned slot,uint32_t site) {
#if defined(FO2_METAL) && defined(__APPLE__)
    std::lock_guard<MachineMutex> guard(machine);
    ModelCalls calls;
    // Version, materials, streams, surfaces, groups, meshes, named objects.
    constexpr uint32_t offsets[]={0xc4,0xa0,0xd0,0x5c,0x58,0x64,0x60};
    if (slot>=7 || stack!=g_esp) fo2_model_failure(site);
    // Keep the queue drain from 0x54c5a0. A callback can change the
    // manager or the open file, so resolve both again after it returns.
    while (pendingModelIO()) {
        g_eax=read32(0x8da72c);
        callGuest(0x559d50,{});
    }
    const auto file=read32(stack+0x4c);
    if (!file || !modelFileIO(file,0,stack+offsets[slot],slot)) fo2_model_failure(site);
#else
    fo2_model_failure(site);
#endif
}

// At 0x58D888 the guest has allocated the entire array and resolved its
// material and stream tables. Commit all surfaces or leave the cursor and
// allocation untouched for the original loop. In comparison mode the hook
// runs after the original loop with EDI pointing just beyond the array.
extern "C" int fo2_model_surfaces(uint32_t stack,uint32_t dest,int after) {
#if defined(FO2_METAL) && defined(__APPLE__)
    static const bool compare=std::getenv("FO2_COMPARE_MODEL_SURFACES")!=nullptr;
    if (compare!=bool(after)) return 0;
    std::lock_guard<MachineMutex> guard(machine);
    const auto file=read32(stack+0x4c);
    auto it=preparedFiles.find(file);
    if (it==preparedFiles.end()) return 0;
    const auto& table=it->second.model;
    const auto count=read32(stack+0x5c);
    const auto streams=read32(stack+0x24);
    if (count!=table.surfaces.size() || !count || table.materials>512 ||
        table.materials!=read32(stack+0xa0) || read32(stack+0xc4)!=0x20000 ||
        !streams || !memory->readable(streams,20*table.streams.size())) return 0;
    const uint32_t end=table.offset+48*count;
    if (modelPosition(file)!=(after ? end : table.offset)) return 0;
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
        // Discard any remaining bytes from the old window. The next refill
        // starts at the object table, even when surfaces span several blocks.
        advanceModelFile(file,end);
        write32(stack+0x18,count);
        write32(stack+0x1c,0);
        write32(stack+0x20,rows.back().topology);
        write32(stack+0x54,rows.back().indices);
    }
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL SURFACES] mode=%s count=%u\n",after ? "compare" : "direct",count);
    return !after;
#else
    return 0;
#endif
}

// Zoom model hierarchy. Phase 0 prepares the row, phase 1 supplies a link
// to the game's container code, phase 2 checks the resulting live object.
extern "C" uint32_t fo2_model_node(uint32_t stack,uint32_t root,unsigned kind,
                                  unsigned phase,uint32_t* length) {
#if defined(FO2_METAL) && defined(__APPLE__)
    static const bool compare=std::getenv("FO2_COMPARE_MODEL_OBJECTS")!=nullptr;
    if (kind>2 || (compare && phase!=2) || (phase==2 && !compare && !fo2content::verify())) return 0;
    std::lock_guard<MachineMutex> guard(machine);
    const auto file=read32(stack+0x4c);
    auto it=preparedFiles.find(file);
    if (it==preparedFiles.end() || (phase!=2 && pendingModelIO())) return 0;
    const auto& model=it->second.model;
    const auto& table=model.objects[kind];
    const auto index=read32(stack+(kind==1 ? 0x18 : 0x10));
    if (index>=table.size() || read32(root+4+4*kind)!=table.size()) return 0;
    const auto& row=table[index];
    const auto position=modelPosition(file);
    if (position<model.tailOffset) return 0;
    const auto pos=position-model.tailOffset;
    constexpr uint32_t strides[]={60,288,240};
    const auto base=read32(root+0x14+4*kind);
    const auto dest=base+strides[kind]*index;
    if (!base || read32(stack+0x14)!=strides[kind]*index || !memory->writable(dest,strides[kind])) return 0;
    if (phase==1) {
        const auto n=read32(stack+(kind ? 0x10 : 0x1c));
        if (n>=row.refs.size() || pos!=row.links+n*4) return 0;
        write32(stack+(kind ? 0x54 : 0x20),row.refs[n]);
        advanceModelFile(file,position+4);
        return 1;
    }
    const auto* data=model.tail.data()+row.data;
    const auto* name=model.tail.data()+row.name;
    const auto* matrix=data+(kind==1 ? 8 : 4);
    if (!phase) {
        if (pos!=row.begin || row.length>=0x4000) return 0;
        if (!kind) {
            std::memcpy(ptr(dest+8,40),row.bounds.data(),40);
            write32(stack+0x18,row.refs.size());
            // The original loop destroys a temporary name after each row.
            write32(stack+0x9c,15);
        } else {
            *length=row.length;
            std::memcpy(ptr(file+4,row.length+1),name,row.length+1);
            std::memcpy(ptr(stack+0x210,64),matrix,64);
            write32(stack+0x20,dest+0x80);
            write32(stack+0xc0,15);
            if (kind==1) write32(stack+0x1c,dest);
        }
        // MESH resumes before the original count read at 0x58DEDC.
        // BMOD already has the count and OBJC has no links.
        advanceModelFile(file,model.tailOffset+row.links-(kind==1 ? 4 : 0));
    } else {
        if (pos!=row.end) throw GuestStop("FAC1 object cursor mismatch");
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
            if (read32(str+20)!=row.length || std::memcmp(ptr(text,row.length+1),name,row.length+1) ||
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
    if (compare==(phase==2) && std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL NODE] mode=%s kind=%u slot=%u links=%zu\n",
                     compare ? "compare" : "direct",kind,index,row.refs.size());
    return kind ? file+4 : 1;
#else
    return 0;
#endif
}

#include "model_nodes.inc"
#if defined(FO2_METAL) && defined(__APPLE__)
namespace {
// Only the temporary name buffer is visible to guest string callbacks.
// The logical cursor and all model data stay in the native registration.
struct ModelPathSession {
    const uint32_t stack;
    uint32_t scratch=0;

    void open(uint32_t path) {
        const auto name=guestString(path);
        auto model=fo2content::openModelPath<fo2content::AppleSHA256>(fo2content::assets(),name);
        if (!model) {
            std::fprintf(stderr,"[FO2 MODEL ERROR] missing or invalid FAC1 path %s\n",name.c_str());
            fo2_model_failure(0x58d20a);
        }
        if (std::getenv("FO2_CONTENT_TRACE"))
            std::fprintf(stderr,"[FO2 MODEL FILE] raw=%zu streams=%zu materials=%u nodes=%zu,%zu,%zu storage=fac1 path=%s\n",
                         model->size(),model->streams.size(),model->materials,model->objects[0].size(),
                         model->objects[1].size(),model->objects[2].size(),name.c_str());
        scratch=allocate(0x4004);
        PreparedModelFile state{std::move(*model)};
        state.cursor=0;
        preparedFiles.emplace(scratch,std::move(state));
        write32(stack+0x4c,scratch);
    }

    void resume() {
        const auto file=read32(stack+0x4c);
        auto it=preparedFiles.find(file);
        if (it==preparedFiles.end() || !it->second.cursor) fo2_model_failure(0x58d5e0);
        scratch=file;
    }

    void close() {
        if (!scratch) return;
        modelFileIO(scratch,1,0);
        write32(stack+0x4c,0);
        heaps->free(GuestHeaps::process,scratch);
        scratch=0;
    }
    ~ModelPathSession() { close(); }
};
}
#endif
#include "model_constructor.inc"
