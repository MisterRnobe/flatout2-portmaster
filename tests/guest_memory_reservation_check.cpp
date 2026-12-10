#include "../runtime/guest/guest_memory.h"
#include <cstdio>
int main() {
    testGuestMemory();
    std::puts("PASS: full 4 GiB reservation, low/high/last-page access, null/range guards and occupied-map preservation");
}
