static void setSceneWorld(uint32_t key) {
    if (!key && read32(0x69be14)) return;
    std::memmove(ptr(0x8e5e80,64),ptr(key ? key : 0x8e5e40,64),64);
    write32(0x69be14,!key);
    write32(0x8e5df4,1);
}
static void setSceneDepth(uint32_t mode) { write32(0x8e56b8,mode); }

static thread_local uint32_t originalScenePass=0;

// Producer only. Dispatch the sorted host records in material groups.
struct SceneQueues {
    fo2guest::SceneSort plan;
    uint64_t batches=0,records=0,declined=0,directGroups=0,guestGroups=0;
    static constexpr bool nativeRace() {
#if defined(FO2_NATIVE_ONLY) && defined(FO2_METAL) && defined(NFS_R36S)
        return true;
#else
        return false;
#endif
    }

    // Only a declined group needs a guest list. Skip the observer once:
    // it has already captured this group and accounted for the decline.
    void fallback(uint32_t pass,uint32_t q,fo2guest::SceneGroup group) {
        ++guestGroups;
        auto base=read32(q+0x140);
        uint32_t capacity=(read32(q+0x148)-base)/4;
        if (capacity<group.count) {
            do { capacity=std::max(4u,capacity+capacity/2); } while (capacity<group.count);
            base=callGuest(0x6035e0,{base,capacity*4},8);
            if (!base) throw GuestStop("Cannot allocate scene fallback list");
            write32(q+0x140,base);
            write32(q+0x148,base+capacity*4);
        }
        for (uint32_t j=0;j<group.count;++j) write32(base+4*j,group.entries[j].address);
        write32(q+0x144,base+4*group.count);
        struct Restore {
            uint32_t eax=g_eax,ecx=g_ecx;
            ~Restore() { originalScenePass=0; g_eax=eax; g_ecx=ecx; }
        } restore;
        originalScenePass=pass;
        g_eax=group.entries->material;
        if (pass==0x557140) {
            g_ecx=q;
            callGuest(pass,{});
        } else callGuest(pass,{q});
        write32(q+0x144,base);
    }

    template<class Dispatch>
    bool submit(uint32_t va,uint32_t q,uint32_t slot,bool& started,fo2guest::PrimaryQueueAudit* primary,Dispatch dispatch) {
        using fo2guest::SortOrder;
        const bool two=va==0x554380,driver=va==0x555dc0;
        const auto order=two ? SortOrder::TwoPass : va==0x554670 ? SortOrder::Depth : SortOrder::Material;
        const uint32_t pass=two ? 0x557320 : driver ? 0x557140 : 0x557060;
        uint32_t range[3],list[3];
        if (slot>=20 || q>UINT32_MAX-0x14f || !readSceneGuest(q+slot*16,range,12)) return false;
        if (primary) range[1]=primary->limit(slot,range[1]);
        if (range[0]==range[1]) return true;
        auto* native=primary ? primary->take(slot,range[0],range[1]) : nullptr;
        if (primary && !native) throw GuestStop("Native sort binding failed");
        if (range[1]>range[2] || !memory->writable(q+slot*16+4,4) ||
            !readSceneGuest(q+0x140,list,12) || !memory->writable(q+0x140,16) ||
            list[2]<list[0] || (list[2]-list[0])%4 ||
            (list[2]!=list[0] && (!list[0] || !memory->writable(list[0],list[2]-list[0]))) ||
            !plan.prepare(readSceneGuest,range[0],range[1],order,native)) {
            if (primary) throw GuestStop("Native sort failed");
            ++declined;
            return false;
        }
        if (native) primary->sorted+=native->size();
        ++batches;
        records+=plan.entries.size();
        started=true;
        write32(q+0x144,list[0]);
        if (two) setSceneWorld(0);
        if (!driver) write32(q+0x14c,two ? 0 : q);
        for (size_t i=0,end;i<plan.entries.size();i=end) {
            end=plan.groupEnd(i);
            fo2guest::SceneGroup group{plan.entries.data()+i,uint32_t(end-i),
                                       native ? &primary->records : nullptr,slot};
            if (dispatch(pass,group)) {
                ++directGroups;
                if (native) primary->consumed+=group.count;
            } else if (primary) throw GuestStop("Native group declined");
            else fallback(pass,q,group);
        }
        if (two) setSceneDepth(4);
        if (native) primary->records[slot].clear();
        write32(q+slot*16+4,range[0]);
        return true;
    }
};
