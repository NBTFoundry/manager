// SPDX-License-Identifier: MPL-2.0
#ifndef NBT_KOMBI_BYTES_HPP
#define NBT_KOMBI_BYTES_HPP
#include <stdint.h>
namespace nbt {
namespace kombi {
inline void put16(uint8_t *p, uint16_t value) {
    p[0] = static_cast<uint8_t>(value >> 8);
    p[1] = static_cast<uint8_t>(value);
}
inline void put32(uint8_t *p, uint32_t value) {
    put16(p, static_cast<uint16_t>(value >> 16));
    put16(p + 2, static_cast<uint16_t>(value));
}
inline uint16_t get16(const uint8_t *p) {
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
}
inline uint32_t get32(const uint8_t *p) {
    return (static_cast<uint32_t>(get16(p)) << 16) | get16(p + 2);
}
} // namespace kombi
} // namespace nbt
#endif
