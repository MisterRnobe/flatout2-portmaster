#pragma once
#include <cstdint>

namespace fo2guest {
void configureSessionMemory(void* base, uint32_t (*allocate)(uint32_t), void (*release)(uint32_t));
void shutdownSession();
}
