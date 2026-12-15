// The model builders share the guest frame with Zoom callbacks. A secondary
// entry already owns that frame, the open file and any published resources.
#if defined(FO2_METAL) && defined(__APPLE__)
namespace {
struct ModelConstructor {
    const uint32_t stack,root;

    void open(uint32_t path) const {
        // Preserve the material factory and context at +0x24 and +0x28.
        std::memset(ptr(root,0x24),0,0x24);
        g_eax=stack+0x2c;
        callGuest(0x54c3b0,{path,9,0,0});
        fo2_model_word(stack,0,0x58d21e);
        fo2_model_version(stack);
        fo2_model_word(stack,1,0x58d28b);
        fo2_model_build_materials(stack,root);
        fo2_model_word(stack,2,0x58d57d);
        fo2_model_build_streams(stack,root,0);
    }

    void fill(unsigned section) const {
        write32(stack+(section==0 || section==2 ? 0x18 : 0x10),0);
        if (!read32(root+4*section)) return;
        if (!section) {
            if (!fo2_model_surfaces(stack,read32(root+0x10),0)) fo2_model_failure(0x58d888);
        } else {
            write32(stack+0x14,0);
            fo2_model_build_nodes(stack,root,section-1);
        }
    }

    void sections(unsigned first) const {
        constexpr uint32_t sites[]={0x58d7f2,0x58da12,0x58dcae,0x58e001};
        constexpr uint32_t offsets[]={0x5c,0x58,0x64,0x60};
        for (unsigned section=first;section<4;++section) {
            fo2_model_word(stack,3+section,sites[section]);
            const auto count=read32(stack+offsets[section]);
            write32(root+4*section,count);
            if (count) write32(root+0x10+4*section,fo2_model_array(stack,section,count,0));
            fill(section);
        }
    }

    void resume(uint32_t entry) const {
        switch (entry) {
        case 0x58d5e0:
            fo2_model_build_streams(stack,root,g_edi);
            return sections(0);
        case 0x58d7d1: {
            const auto left=read32(stack+0x1c);
            if (!left) fo2_model_failure(entry);
            write32(stack+0x1c,left-1);
            if (left>1) fo2_model_build_streams(stack,root,g_edi+20);
            return sections(0);
        }
        case 0x58d86d:
            write32(root+0x10,g_eax);
            write32(root,read32(stack+0x5c));
            fill(0);
            return sections(1);
        case 0x58da50:
            fo2_model_array(stack,1,g_edx,g_ecx);
            g_eax=g_edi;
            [[fallthrough]];
        case 0x58da74:
            write32(root+0x14,g_eax);
            write32(root+4,read32(stack+0x58));
            fill(1);
            return sections(2);
        case 0x58da94: case 0x58dbb0: case 0x58dbf5: case 0x58dc45:
            fo2_model_build_nodes(stack,root,0);
            return sections(2);
        case 0x58dd40:
            write32(root+0x18,g_eax);
            [[fallthrough]];
        case 0x58dd4a:
            fill(2);
            return sections(3);
        case 0x58e058:
            write32(root+0x1c,g_eax);
            return fill(3);
        default:
            fo2_model_failure(entry);
        }
    }

    void close() const {
        const auto file=read32(stack+0x4c);
        // Use the shared Zoom close and file destructor. Close clears the
        // handle before the temporary material strings are destroyed.
        g_esi=stack+0x2c;
        callGuest(0x54c540,{});
        g_esi=stack+0x130;
        callGuest(0x58e420,{});
        g_eax=stack+0x2c;
        g_eax=callGuest(0x54c410,{});
        if (read32(stack+0x4c) || preparedFiles.count(file)) fo2_model_failure(0x58e416);
    }
};
}
#endif

extern "C" void fo2_construct_model(uint32_t entry) {
#if defined(FO2_METAL) && defined(__APPLE__)
    std::lock_guard<MachineMutex> guard(machine);
    // These entries are inside the retired per-surface parser. Reject
    // them before accessing a potentially incomplete constructor frame.
    if (entry==0x58d890 || entry==0x58d940 || entry==0x58d9af || entry==0x58d9ee)
        fo2_model_failure(entry);
    const bool start=entry==0x58d1d0;
    if (start) {
        const auto frame=g_esp-4;
        const auto stack=(frame&~15u)-0xa50;
        if (!memory->writable(stack,frame-stack+4)) fo2_model_failure(entry);
        write32(frame,g_ebp);
        write32(stack,g_edi);
        write32(stack+4,g_esi);
        write32(stack+8,g_ebx);
        g_ebp=frame;
        g_esp=stack;
        g_ebx=0;
    }
    const auto frame=g_ebp,stack=g_esp;
    const auto root=read32(frame+8);
    if (!root || !memory->writable(root,0x2c)) fo2_model_failure(entry);
    const ModelConstructor model{stack,root};
    if (start) {
        g_edi=root;
        model.open(read32(frame+12));
        model.sections(0);
    } else {
        model.resume(entry);
    }
    model.close();
    if (g_esp!=stack || g_ebp!=frame) fo2_model_failure(entry);
    g_edi=read32(stack);
    g_esi=read32(stack+4);
    g_ebx=read32(stack+8);
    g_ebp=read32(frame);
    g_esp=frame+16; // saved EBP, return address and two callee-cleaned arguments
    if (std::getenv("FO2_CONTENT_TRACE"))
        std::fprintf(stderr,"[FO2 MODEL CONSTRUCTOR] entry=%08x closed=1\n",entry);
#else
    fo2_model_failure(entry);
#endif
}
