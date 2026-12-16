#include "scene_sort.h"

// Producer only. In verification mode the original sorters publish each list
// and the pass hooks compare it to the host plan before drawing.
struct SceneQueues {
    fo2guest::SceneSort plan;
    size_t cursor=0;
    uint32_t expected=0,queue=0;
    uint64_t batches=0,records=0,declined=0;
    const bool verify=std::getenv("FO2_VERIFY_SORT")!=nullptr;

    void finish() {
        if (expected) throw GuestStop("Incomplete scene sort");
    }
    void check(uint32_t pass,uint32_t material) {
        if (!expected) return;
        auto list=read32(queue+0x140);
        auto end=plan.groupEnd(cursor);
        if (pass!=expected || material!=plan.entries[cursor].material ||
            read32(queue+0x144)-list!=4*(end-cursor))
            throw GuestStop("Scene sort group mismatch at "+hex(pass));
        for (auto i=cursor;i<end;++i)
            if (read32(list+4*(i-cursor))!=plan.entries[i].address)
                throw GuestStop("Scene sort order mismatch at "+hex(pass));
        cursor=end;
        if (cursor==plan.entries.size()) expected=0;
    }

    bool submit(uint32_t va,uint32_t q,uint32_t slot,bool& started) {
        using fo2guest::SortOrder;
        const bool two=va==0x554380,driver=va==0x555dc0;
        const auto order=two ? SortOrder::TwoPass : va==0x554670 ? SortOrder::Depth : SortOrder::Material;
        const uint32_t pass=two ? 0x557320 : driver ? 0x557140 : 0x557060;
        uint32_t range[3],list[3];
        if (slot>=20 || q>UINT32_MAX-0x14f || !readSceneGuest(q+slot*16,range,12)) return false;
        if (range[0]==range[1]) return !verify;
        if (range[1]>range[2] || !memory->writable(q+slot*16+4,4) ||
            !readSceneGuest(q+0x140,list,12) || !memory->writable(q+0x140,16) ||
            list[2]<list[0] || (list[2]-list[0])%4 ||
            (list[2]!=list[0] && (!list[0] || !memory->writable(list[0],list[2]-list[0]))) ||
            !plan.prepare(readSceneGuest,range[0],range[1],order)) {
            ++declined;
            return false;
        }
        ++batches;
        records+=plan.entries.size();
        if (verify) {
            queue=q;
            cursor=0;
            expected=pass;
            return false;
        }

        // Reserve once before publishing any group. Keep the guest vector
        // reusable by the other scene passes and its original destructor.
        uint32_t capacity=(list[2]-list[0])/4,base=list[0];
        size_t largest=0;
        for (size_t i=0,end;i<plan.entries.size();i=end) {
            end=plan.groupEnd(i);
            largest=std::max(largest,end-i);
        }
        if (capacity<largest) {
            do { capacity=std::max(4u,capacity+capacity/2); } while (capacity<largest);
            base=callGuest(0x6035e0,{base,capacity*4},8);
            if (!base) { ++declined; return false; }
            started=true;
            write32(q+0x140,base);
            write32(q+0x148,base+capacity*4);
        }
        started=true;
        State saved;
        saved.save();
        write32(q+0x144,base);
        uint32_t renderer=0,table=0;
        if (two) {
            renderer=read32(0x8da718);
            table=read32(renderer);
            g_ecx=renderer;
            callGuest(read32(table+0xa4),{});
        }
        if (!driver) write32(q+0x14c,two ? 0 : q);
        for (size_t i=0,end;i<plan.entries.size();i=end) {
            end=plan.groupEnd(i);
            for (auto j=i;j<end;++j) write32(base+4*(j-i),plan.entries[j].address);
            write32(q+0x144,base+4*(end-i));
            // Enter the same observed pass as the original caller, including
            // its per-material fallback when a packet cannot be submitted.
            g_eax=plan.entries[i].material;
            if (driver) {
                g_ecx=q;
                callGuest(pass,{});
            } else callGuest(pass,{q});
            write32(q+0x144,base);
        }
        if (two) {
            g_ecx=renderer;
            callGuest(read32(table+0x68),{3,4});
        }
        write32(q+slot*16+4,range[0]);
        saved.load();
        return true;
    }
};
