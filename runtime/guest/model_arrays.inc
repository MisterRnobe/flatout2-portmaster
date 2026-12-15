// The guest deletes arrays from the start of the allocation. Surface and
// group rows follow a count word, matrix-bearing rows have a 16-byte prefix.
#if defined(FO2_METAL) && defined(__APPLE__)
namespace {
enum class ModelArray : unsigned { Surface, Group, Mesh, Object };
constexpr uint32_t modelStrides[]={sizeof(fo2guest::ModelSurface),60,288,240};

void initializeModelRows(uint32_t base,ModelArray kind,uint32_t count) {
    const auto stride=modelStrides[unsigned(kind)];
    std::memset(ptr(base,count*stride),0,count*stride);
    for (uint32_t i=0,row=base;i<count;++i,row+=stride) {
        switch (kind) {
        case ModelArray::Surface:
            write32(row+8,0x300);
            write32(row+0x14,4);
            break;
        case ModelArray::Group:
            write32(row,0x67b034);
            write32(row+4,1);
            break;
        case ModelArray::Mesh:
        case ModelArray::Object:
            // Base transform (0x54cec0), including the inline empty name.
            write32(row,kind==ModelArray::Mesh ? 0x67ae30 : 0x67af94);
            write32(row+0xe4,15);
            for (unsigned j=0;j<4;++j) {
                write32(row+0x40+20*j,0x3f800000);
                write32(row+0x80+20*j,0x3f800000);
            }
            if (kind==ModelArray::Mesh) {
                write32(row+4,1);
                write32(row+0x10c,UINT32_MAX);
            }
            break;
        }
    }
}

uint32_t allocateModelRows(ModelArray kind,uint32_t count) {
    const auto bytes=count*modelStrides[unsigned(kind)];
    const uint32_t prefix=unsigned(kind)<2 ? 4 : 16;
    const auto allocation=callGuest(0x6035ce,{bytes+prefix},4);
    if (!allocation || !memory->writable(allocation,bytes+prefix)) fo2_model_failure(0x58d808);
    write32(allocation,count);
    const auto base=allocation+prefix;
    initializeModelRows(base,kind,count);
    return base;
}

// Exercise the game's deleting destructors only on private scratch arrays.
// Flags 2|1 select array destruction and release of the prefixed allocation.
void checkModelArray(ModelArray kind,uint32_t prefix) {
    constexpr uint32_t destructors[]={0,0x58e4d0,0x58e560,0x58e640};
    const auto section=unsigned(kind);
    for (uint32_t count:{3u,1u,2u}) {
        const auto base=allocateModelRows(kind,count);
        const auto allocation=base-prefix;
        if (read32(allocation)!=count) throw GuestStop("FAC1 array prefix mismatch");
        if (kind==ModelArray::Surface) {
            callGuest(0x6023ed,{allocation},4);
        } else {
            if (kind==ModelArray::Group) {
                const auto links=callGuest(0x6035ce,{4},4);
                if (!links) throw GuestStop("FAC1 test vector allocation failed");
                write32(base+0x30,links);
                write32(base+0x34,links);
                write32(base+0x38,links+4);
            }
            g_ecx=base;
            if (callGuest(destructors[section],{3})!=allocation)
                throw GuestStop("FAC1 array destructor address mismatch");
        }
    }
    std::fprintf(stderr,"[FO2 MODEL DELETE] section=%u cycles=3\n",section);
}
}
#endif

extern "C" uint32_t fo2_model_array(uint32_t stack,unsigned section,uint32_t count,uint32_t resume) {
#if defined(FO2_METAL) && defined(__APPLE__)
    std::lock_guard<MachineMutex> guard(machine);
    ModelCalls calls;
    if (g_esp!=stack || section>3 || !count || count>4096) fo2_model_failure(0x58d808);
    const auto kind=ModelArray(section);
    const auto bytes=count*modelStrides[section];
    if (resume) {
        // DA50 can enter mid-loop with ECX pointing to the next group.
        if (kind!=ModelArray::Group || !memory->writable(resume,bytes)) fo2_model_failure(0x58da50);
        initializeModelRows(resume,kind,count);
        return resume;
    }
    const uint32_t prefix=section<2 ? 4 : 16;
    static const bool check=std::getenv("FO2_VERIFY_MODEL_ARRAYS")!=nullptr;
    static bool checked[4]{};
    if (check && !checked[section]) {
        checked[section]=true;
        checkModelArray(kind,prefix);
    }
    const auto base=allocateModelRows(kind,count);
    if (prefix==16) write32(stack+0x28,base);
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL ARRAY] section=%u count=%u prefix=%u base=%08x\n",section,count,prefix,base);
    return base;
#else
    fo2_model_failure(0x58d808);
#endif
}
