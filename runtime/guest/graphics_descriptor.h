#pragma once
#include <stdint.h>

// 0x7e000000..0x7e00ffff holds callable tokens. The rest of the reserved
// graphics range is data, never a guest address. Keep the full serial in
// the object map for long-lived caches, only its low 20 bits fit here.
static inline uint32_t fo2_descriptor(uint32_t kind, uint32_t serial) {
    return kind && kind <= 15 ? 0x7e000000u | (kind << 20) | (serial & 0xfffffu) : 0;
}
static inline uint32_t fo2_descriptor_kind(uint32_t value) {
    return (value >> 24) == 0x7eu ? (value >> 20) & 15u : 0;
}
static inline uint32_t fo2_method_token(uint32_t kind, uint32_t slot) {
    static const uint8_t counts[] = {0,17,119,22,22,17,14,14,5,5,5,6,8,10,22,11};
    return kind < sizeof counts && slot < counts[kind]
        ? 0x7e000000u + (kind << 12) + (slot << 4) : 0;
}
