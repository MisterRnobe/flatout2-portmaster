#include "../runtime/guest/guest_memory.h"
#include <cstdio>
#ifdef FO2_COMPACT_GUEST_MEMORY
#include "../runtime/guest/guest_heap.h"
#endif
int main() {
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
