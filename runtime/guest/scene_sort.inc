static void setSceneWorld(uint32_t key) {
    if (!key && read32(0x69be14)) return;
    std::memmove(ptr(0x8e5e80,64),ptr(key ? key : 0x8e5e40,64),64);
    write32(0x69be14,!key);
    write32(0x8e5df4,1);
}
static void setSceneDepth(uint32_t mode) { write32(0x8e56b8,mode); }

// Producer only. Dispatch the sorted host records in material groups.
struct SceneQueues {
    fo2guest::SceneSort plan;
    uint64_t batches=0,records=0,groups=0,directGroups=0;
    static bool nativeRace() {
#if defined(FO2_NATIVE_ONLY) && defined(FO2_METAL) && defined(NFS_R36S)
        return true;
#elif defined(FO2_METAL) && defined(NFS_R36S)
        static const bool rt=[] {
            const char* mode=std::getenv("FO2_REFLECTION_MODE");
            return mode && !std::strcmp(mode,"rt");
        }();
        return rt && fo2scene::live();
#else
        return false;
#endif
    }

    template<class Dispatch>
    bool submit(uint32_t va,uint32_t slot,fo2guest::PrimaryQueueAudit& primary,Dispatch dispatch) {
        using fo2guest::SortOrder;
        const bool two=va==0x554380,driver=va==0x555dc0;
        const auto order=two ? SortOrder::TwoPass : va==0x554670 ? SortOrder::Depth : SortOrder::Material;
        const uint32_t pass=two ? 0x557320 : driver ? 0x557140 : 0x557060;
        if (primary.records[slot].empty()) return true;
        const auto* bucket=primary.take(slot);
        if (!bucket || !plan.prepare(readSceneGuest,*bucket,order)) throw GuestStop("Native sort failed");
        primary.sorted+=bucket->size();
        uint32_t world=two ? 0 : UINT32_MAX;
        ++batches;
        records+=plan.entries.size();
        if (two) setSceneWorld(0);
        for (size_t i=0,end;i<plan.entries.size();i=end) {
            end=plan.groupEnd(i);
            fo2guest::SceneGroup group{plan.entries.data()+i,uint32_t(end-i),
                                       &primary.records,slot};
            group.world=&world;
            ++groups;
            if (!dispatch(pass,group)) throw GuestStop("Native group declined");
            ++directGroups;
            primary.consumed+=group.count;
        }
        if (two) setSceneDepth(4);
        primary.records[slot].clear();
        return true;
    }
};
