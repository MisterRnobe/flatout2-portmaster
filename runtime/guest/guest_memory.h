#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <string>
#include <sys/mman.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#include <mach/mach.h>
#if !TARGET_OS_IPHONE
#include <mach/mach_vm.h>
#endif
#endif
#include <unistd.h>
#include <map>
#ifdef FO2_GLES2
#include <atomic>
#include <memory>
#endif
#include <algorithm>

// The guest's virtual address space, independent of host pointer values.
// Reserve only: committed regions are explicitly made accessible on demand.
// A 64-bit host normally reserves the full 4 GB. A 32-bit host (armeabi-v7a) cannot:
// the Java heap and ART's boot image sit inside any 2 GB window, so it reserves
// 1 GB and GuestHeaps keeps every guest allocation below that.
class GuestMemory {
public:
#if defined(FO2_COMPACT_GUEST_MEMORY) || (defined(__APPLE__) && TARGET_OS_IPHONE && defined(__arm__))
    static constexpr uint64_t size = uint64_t{768} << 20;
    static constexpr uint32_t virtualAllocBase = 0x28000000u;
    static constexpr uint32_t virtualAllocEnd = uint32_t(size);
#elif UINTPTR_MAX > 0xffffffffu
    static constexpr uint64_t size = uint64_t{1} << 32;
#else
    static constexpr uint64_t size = uint64_t{1} << 30;
    // Keep the 128 MiB VirtualAlloc range inside the translated window.
    static constexpr uint32_t virtualAllocBase = 0x38000000u;
    static constexpr uint32_t virtualAllocEnd = uint32_t(size);
#endif
private:
    void* base_ = MAP_FAILED;
    std::map<uint64_t,uint64_t> committed_;
    std::map<uint64_t,uint32_t> protection_;
    uint64_t page_=static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
#ifdef FO2_GLES2
    // Index committed, guest-readable pages only. 192 KiB for the armv7 window.
    using Flag=std::atomic<uint8_t>;
    std::unique_ptr<Flag[]> scenePages_{new Flag[size>>12]{}};
    void markScenePages(uint64_t first,uint64_t end,bool read) {
        for (auto i=first>>12;i<(end>>12);++i)
            scenePages_[i].store(read,std::memory_order_relaxed);
    }
#endif
    bool accessible(uint32_t va,uint64_t bytes,bool write)const{
        if(!bytes)return true;if(uint64_t(va)>=size||bytes>size-va)return false;
        auto region=committed_.upper_bound(va);if(region==committed_.begin())return false;
        --region;if(uint64_t(va)+bytes>region->second)return false;
        for(uint64_t page=uint64_t(va)/page_*page_;page<uint64_t(va)+bytes;page+=page_){
            auto found=protection_.find(page);uint32_t value=found==protection_.end()?4:found->second;
            if(write?(value!=4&&value!=8&&value!=0x40&&value!=0x80):(value==1||value==0x10))return false;
        }return true;
    }
public:
    GuestMemory() {
#if defined(FO2_COMPACT_GUEST_MEMORY) && defined(NFS_FIXED_GUEST_BASE)
#error "Compact guest memory requires a dynamically selected guest base"
#endif
#ifdef NFS_FIXED_GUEST_BASE
        // Lifted code compiled with NFS_FIXED_GUEST_BASE adds this constant to every guest address
        // (arm64_guest.h): the reservation must land exactly there.
        void* want = reinterpret_cast<void*>(static_cast<uintptr_t>(NFS_FIXED_GUEST_BASE));
#ifdef __APPLE__
        // Darwin may ignore mmap's address hint. A fixed Mach allocation fails
        // if any part is occupied; unlike MAP_FIXED it never replaces a mapping.
#if TARGET_OS_IPHONE
        // iPhoneOS exposes vm_map, not mach_vm_map. On its 64-bit ABI both
        // address and length retain the entire 4 GiB reservation.
        static_assert(sizeof(vm_address_t)==8 && sizeof(vm_size_t)==8);
        vm_address_t address = reinterpret_cast<uintptr_t>(want);
        const kern_return_t status = vm_map(mach_task_self(), &address, size,
#else
        mach_vm_address_t address = reinterpret_cast<uintptr_t>(want);
        const kern_return_t status = mach_vm_map(mach_task_self(), &address, size,
#endif
            0, VM_FLAGS_FIXED, MEMORY_OBJECT_NULL, 0, FALSE, VM_PROT_NONE,
            VM_PROT_READ | VM_PROT_WRITE, VM_INHERIT_NONE);
        base_ = status == KERN_SUCCESS ? reinterpret_cast<void*>(address) : MAP_FAILED;
        if(status!=KERN_SUCCESS)throw std::runtime_error(
            std::string("Guest 4 GiB fixed reservation failed at ")+std::to_string(reinterpret_cast<uintptr_t>(want))+
            ": "+mach_error_string(status));
#else
        base_ = mmap(want, size_t(size), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
#endif
        if (base_ != MAP_FAILED && base_ != want) { munmap(base_, size_t(size)); base_ = MAP_FAILED; }
        if (base_ == MAP_FAILED) throw std::runtime_error("Guest address space could not be reserved at the fixed base");
#elif defined(__APPLE__) && TARGET_OS_IPHONE && (defined(FO2_COMPACT_GUEST_MEMORY) || defined(__arm__))
        vm_address_t address = 0;
        const auto status = vm_map(mach_task_self(), &address, size, 0,
            VM_FLAGS_ANYWHERE, MEMORY_OBJECT_NULL, 0, FALSE, VM_PROT_NONE,
            VM_PROT_READ | VM_PROT_WRITE, VM_INHERIT_NONE);
        if (status != KERN_SUCCESS)
            throw std::runtime_error(std::string("Compact guest reservation failed: ") + mach_error_string(status));
        base_ = reinterpret_cast<void*>(address);
#else
        base_ = mmap(nullptr, size_t(size), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (base_ == MAP_FAILED) throw std::runtime_error("Guest address-space reservation failed");
#endif
#ifdef MADV_HUGEPAGE
        // The game's working set is hundreds of MB of pointer-chasing data. With 4 KB pages an in-order
        // Cortex-A35 (R36S) spends much of its time on TLB misses; 2 MB pages cover the same data with
        // 512x fewer entries. Only a hint: ignored where transparent huge pages are disabled.
        madvise(base_, size_t(size), MADV_HUGEPAGE);
#endif
    }
    GuestMemory(const GuestMemory&) = delete;
    GuestMemory& operator=(const GuestMemory&) = delete;
    ~GuestMemory() { if (base_ != MAP_FAILED) munmap(base_, size_t(size)); }
    void* base() const { return base_; }
    bool readable(uint32_t va,uint64_t bytes)const{
        return accessible(va,bytes,false);
    }
#ifdef FO2_GLES2
    bool sceneReadable(uint32_t va,size_t bytes) const {
        // Keep the full range check for cross-page reads and unusual host pages.
        if (page_%4096 || bytes>4096-(va&4095)) return readable(va,bytes);
        return !bytes || (va<size && scenePages_[va>>12].load(std::memory_order_relaxed));
    }
#endif
    bool writable(uint32_t va,uint64_t bytes)const{return accessible(va,bytes,true);}
    // x86 execute permissions are guest metadata. ARM64 never executes these bytes.
    bool protect(uint32_t va,uint64_t bytes,uint32_t flags,uint32_t& previous){
        if(!bytes||uint64_t(va)>=size||bytes>size-va)return false;
        if(flags!=1&&flags!=2&&flags!=4&&flags!=8&&flags!=0x10&&flags!=0x20&&flags!=0x40&&flags!=0x80)return false;
        uint64_t start=uint64_t(va)/page_*page_,end=(uint64_t(va)+bytes+page_-1)/page_*page_;
        auto region=committed_.upper_bound(start);if(region==committed_.begin())return false;
        --region;if(end>region->second)return false;
        int native=flags==1?PROT_NONE:PROT_READ;
        if(flags==4||flags==8||flags==0x40||flags==0x80)native|=PROT_WRITE;
        auto old=protection_.find(start);uint32_t first=old==protection_.end()?4:old->second;
        if(mprotect(static_cast<unsigned char*>(base_)+start,end-start,native))return false;
        for(uint64_t page=start;page<end;page+=page_)protection_[page]=flags;
#ifdef FO2_GLES2
        markScenePages(start,end,flags!=1 && flags!=0x10);
#endif
        previous=first;return true;
    }
    void* address(uint32_t va, uint64_t bytes) const {
        if (uint64_t(va) >= size || bytes > size - va) throw std::out_of_range("Guest range outside the guest address space");
        return static_cast<unsigned char*>(base_) + va;
    }
#if defined(FO2_COMPACT_GUEST_MEMORY) || (defined(__APPLE__) && TARGET_OS_IPHONE && defined(__arm__))
    // Keep virtual addresses stable while returning physical pages to iOS.
    // The heap lock excludes reuse. Never replace a page shared with a
    // neighbour or a range with explicit guest protections.
    void discardFreedHeapPages(uint32_t va, uint32_t bytes) {
        if (bytes < 128 * 1024) return;
        const uint64_t start=(uint64_t(va)+page_-1)/page_*page_;
        const uint64_t end=(uint64_t(va)+bytes)/page_*page_;
        if (end<=start || end>size) return;
        auto region=committed_.upper_bound(start);
        if (region==committed_.begin() || std::prev(region)->second<end) return;
        auto protectedPage=protection_.lower_bound(start);
        if (protectedPage!=protection_.end() && protectedPage->first<end) return;
        void* target=address(uint32_t(start),end-start);
        (void)mmap(target,end-start,PROT_READ|PROT_WRITE,
                   MAP_FIXED|MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    }
#endif
    void commit(uint32_t va, uint64_t bytes) {
        if (!bytes) throw std::invalid_argument("Empty guest commit");
        address(va, bytes);
        const uint64_t page = static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
        const uint64_t start = uint64_t(va) / page * page;
        const uint64_t end = (uint64_t(va) + bytes + page - 1) / page * page;
        // Keep page zero inaccessible to diagnose guest null pointers.
        if (!start) throw std::invalid_argument("Guest null page cannot be committed");
        // Heap blocks share host pages. Committing a neighboring block must
        // preserve protections already applied to an existing page.
        uint64_t cursor=start;auto existing=committed_.upper_bound(start);
        if(existing!=committed_.begin()){auto before=std::prev(existing);if(before->second>start)existing=before;}
        while(cursor<end){
            if(existing!=committed_.end()&&existing->first<=cursor){cursor=std::max(cursor,existing->second);++existing;continue;}
            uint64_t limit=existing==committed_.end()?end:std::min(end,existing->first);
            if(mprotect(static_cast<unsigned char*>(base_)+cursor,limit-cursor,PROT_READ|PROT_WRITE))throw std::runtime_error("Guest commit failed");
#ifdef FO2_GLES2
            // Only fill newly committed gaps. A neighbour can be protected.
            markScenePages(cursor,limit,true);
#endif
            cursor=limit;
        }
        uint64_t mergedStart=start,mergedEnd=end;
        auto region=committed_.lower_bound(start);
        if(region!=committed_.begin()){auto previous=std::prev(region);if(previous->second>=start)region=previous;}
        while(region!=committed_.end()&&region->first<=mergedEnd){mergedStart=std::min(mergedStart,region->first);mergedEnd=std::max(mergedEnd,region->second);region=committed_.erase(region);}
        committed_.emplace(mergedStart,mergedEnd);
    }
};

inline void testGuestMemory() {
    GuestMemory mem;
    // Exercise the game image range and addresses with the high guest bit set.
    for (uint32_t va : {0x00400000u, uint32_t(GuestMemory::size/2), uint32_t(GuestMemory::size-0x10000u)}) {
        mem.commit(va, 4);
        const uint32_t expected = va ^ 0x12345678u;
        std::memcpy(mem.address(va, 4), &expected, 4);
        uint32_t actual = 0; std::memcpy(&actual, mem.address(va, 4), 4);
        if (actual != expected) throw std::runtime_error("Guest memory round trip failed");
    }
    bool rejected = false;
    try { mem.address(uint32_t(GuestMemory::size-1), 2); } catch (const std::out_of_range&) { rejected = true; }
    if (!rejected) throw std::runtime_error("Guest wraparound was accepted");
    if(mem.readable(0,1)||mem.readable(0x30000000,1)||!mem.readable(0x400000,4)||mem.readable(uint32_t(GuestMemory::size-1),2))throw std::runtime_error("Guest committed range validation failed");
#ifdef NFS_FIXED_GUEST_BASE
    // A fixed reservation must fail without replacing any live mapping.
    rejected=false;
    try { GuestMemory occupied; } catch(const std::runtime_error&) { rejected=true; }
    uint32_t retained=0;std::memcpy(&retained,mem.address(0x00400000u,4),4);
    if(!rejected||retained!=(0x00400000u^0x12345678u))
        throw std::runtime_error("Guest reservation replaced an existing mapping");
#endif
}
