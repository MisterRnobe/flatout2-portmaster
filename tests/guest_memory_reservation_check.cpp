#include "../runtime/guest/guest_memory.h"
#include <cstdio>
#ifdef FO2_COMPACT_GUEST_MEMORY
#include "../runtime/guest/guest_heap.h"
#endif
#ifdef FO2_GLES2
static void checkScenePages() {
    GuestMemory mem;
    const auto page=uint32_t(sysconf(_SC_PAGESIZE));
    auto compare=[&](uint32_t address) {
        for (size_t n:{size_t(0),size_t(1),size_t(64),size_t(4096),size_t(page+1),SIZE_MAX})
            if (mem.sceneReadable(address,n)!=mem.readable(address,n))
                throw std::runtime_error("Scene read permissions differ");
    };
    compare(0);
    compare(UINT32_MAX);
    compare(uint32_t(GuestMemory::size-1));
    mem.commit(GuestMemory::size-page,page);
    compare(uint32_t(GuestMemory::size-1));
    mem.commit(3*page,1);
    uint32_t previous=0;
    for (uint32_t flags:{1,2,4,8,0x10,0x20,0x40,0x80}) {
        if (!mem.protect(3*page+3,1,flags,previous)) throw std::runtime_error("protect failed");
        mem.commit(2*page,3*page);
        for (uint32_t a=page;a<=6*page;a+=4096) {
            compare(a-1);
            compare(a);
            compare(a+1);
        }
    }
    if (mem.protect(page,2*page,1,previous)) throw std::runtime_error("protected a hole");
    compare(2*page);
    std::puts("PASS: indexed scene permissions, overlap, protection changes and range boundaries");
}
#endif
int main() {
#ifdef FO2_GLES2
    checkScenePages();
#endif
    testGuestMemory();
#ifdef FO2_COMPACT_GUEST_MEMORY
    static_assert(GuestMemory::size == (768ull << 20));
    static_assert(GuestHeaps::secondArena + GuestHeaps::secondArenaSize == GuestMemory::virtualAllocBase);
    static_assert(GuestMemory::virtualAllocEnd == GuestMemory::size);
    static_assert(GuestHeaps::containsThunkAddress(GuestHeaps::firstArena));
    static_assert(GuestHeaps::containsThunkAddress(GuestHeaps::secondArena));
    static_assert(!GuestHeaps::containsThunkAddress(GuestHeaps::firstArenaEnd));
    static_assert(!GuestHeaps::containsThunkAddress(GuestMemory::virtualAllocBase));
    GuestMemory memory;
    testGuestHeaps(memory);
    GuestHeaps heaps(memory);
    const auto heap=GuestHeaps::process;
    const auto left=heaps.alloc(heap,0,16);
    constexpr uint32_t bytes=512*1024;
    const auto block=heaps.alloc(heap,0,bytes);
    const auto right=heaps.alloc(heap,0,16);
    auto at=[&](uint32_t a)->uint8_t& {return *static_cast<uint8_t*>(memory.address(a,1));};
    at(left)=11; at(right)=22; at(block+bytes/2)=33;
    if (!heaps.free(heap,block) || at(left)!=11 || at(right)!=22 ||
        heaps.alloc(heap,0,bytes)!=block || at(block+bytes/2)!=0)
        throw std::runtime_error("Large heap reclaim or neighbour preservation failed");
    uint32_t old=0;
    at(block+bytes/2)=44;
    if (!memory.protect(block+bytes/2,1,2,old) || !heaps.free(heap,block) ||
        at(block+bytes/2)!=44 || memory.writable(block+bytes/2,1))
        throw std::runtime_error("Reclaim affected protected pages");
    std::puts("PASS: dynamic 768 MiB window, heap arenas, thunk and VirtualAlloc boundaries");
#else
    std::puts("PASS: full 4 GiB reservation, low/high/last-page access, null/range guards and occupied-map preservation");
#endif
}
