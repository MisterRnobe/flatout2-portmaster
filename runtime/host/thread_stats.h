#pragma once
#include <cstdint>

namespace fo2host {
// First present selects the producer until the FIFO has drained and joined.
void noteGameThread();
void clearGameThread();
uint64_t waitTotal(int kind);
}

extern "C" bool nfsIsGameThread();
extern "C" void nfsCsWait(uint32_t address, uint64_t ns);
extern "C" void nfsWaitAdd(int kind, uint64_t value);
